"""Cell-resolved activation and R2S using the installed OpenMC implementation."""
import copy
import os
from types import SimpleNamespace
from pathlib import Path
from activation_groups import activation_energies, prepare_activation_data
from neutronics import dose_step_indices, schedule
from runtime_support import status, write_json, run_subprocess


def run_workflow(model, cfg, threads):
    import openmc
    import openmc.deplete as deplete
    options = cfg['neutronics']
    energies = activation_energies(options)
    times, rates = schedule(options)
    if options['workflow'] == 'r2s':
        indices = dose_step_indices(options['schedule'], options.get('photonTimeIndices'))
    chain = str(Path(options['chainFile']).resolve())
    openmc.config['chain_file'] = chain
    from activation_regions import activation_regions, photon_sources
    from solver_tasks import _neutron_window_output, _photon_time_settings, _r2s_inventory_solver, _r2s_settings, _resolve_runtime_files
    _resolve_runtime_files(model)
    photon_settings = None
    if options['workflow'] == 'r2s':
        photon_settings = _r2s_settings(model.settings, cfg, 'photon')
        model.settings = _r2s_settings(model.settings, cfg, 'neutron')
    regions = activation_regions(model, cfg, [dict(cell=i) for i in options['activationCells']],
                                 options['workflow'] == 'r2s', measure=True)
    cells = model.geometry.get_all_cells()
    domains = [cells[r['cell']] for r in regions]
    all_mats = {m.id:m for m in model.materials}
    write_json('activation-regions.json', dict(regions=regions))
    # Use the same measured volumes for depletion and for dose normalization.
    by_cell = {}
    for r in regions:
        by_cell.setdefault(r['cell'], []).append(r)
        key = f"{r['cell']}:{r['instance']}"
        options.setdefault('instanceVolumes', {})[key] = r['volumeCm3']
        if 'volumeStdCm3' in r:
            options.setdefault('instanceVolumeStdCm3', {})[key] = r['volumeStdCm3']
    for cid, parts in by_cell.items():
        if len(parts) == cells[cid].num_instances:
            options.setdefault('cellVolumes', {})[str(cid)] = sum(r['volumeCm3'] for r in parts)
            if any('volumeStdCm3' in r for r in parts):
                from math import hypot
                options.setdefault('cellVolumeStdCm3', {})[str(cid)] = hypot(*[r.get('volumeStdCm3',0.) for r in parts])
    photon_model = copy.deepcopy(model)
    photon_ids = {row['id'] for row in cfg.get('tallies', []) if row.get('response', {}).get('particle') == 'photon'}
    photon_model.tallies = openmc.Tallies([t for t in photon_model.tallies if t.id in photon_ids])
    if options['workflow'] == 'r2s' and not photon_model.tallies:
        raise ValueError('No photon response tallies survived model construction')
    for tally in photon_model.tallies:
        for filter_ in tally.filters:
            mesh = getattr(filter_, 'mesh', None)
            if mesh is not None and getattr(mesh, 'filename', None):
                mesh.filename = str(Path(mesh.filename).resolve())
    if photon_settings is not None:
        photon_model.settings = photon_settings
    output = Path('activation-workflow').resolve()
    output.mkdir(exist_ok=True)
    status('neutron_transport', stage=1, stages=3)
    window_report_cfg = cfg if options['workflow'] == 'activation' else None
    if all(c.num_instances == 1 and c.fill_type == 'material' for c in domains):
        for cell, r in zip(domains, regions):
            cell.volume = r['volumeCm3']
        manager = deplete.R2SManager(model, domains, photon_model=photon_model)
        with _neutron_window_output(model.settings, output / 'neutron_transport',
                                    report_cfg=window_report_cfg, output=True) as run_kwargs:
            manager.step1_neutron_transport(output / 'neutron_transport',
                micro_kwargs=dict(chain_file=chain, energies=energies, run_kwargs=run_kwargs))
        prepare_activation_data(manager.results['fluxes'], manager.results['micros'],
                                output / 'neutron_transport', saved_by_manager=True)
        status('activation', stage=2, stages=3)
        with _r2s_inventory_solver():
            manager.step2_activation(times, rates, 's', output / 'activation', operator_kwargs={'chain_file':chain})
        results = manager.results['depletion_results']
        materials = manager.results['activation_materials']
    else:
        # Score separate fluxes even for two copies of the same material and cell.
        phase = output/'neutron_transport'
        phase.mkdir(exist_ok=True)
        bins = [(r['cell'],r['instance']) for r in regions]
        with _neutron_window_output(model.settings, phase, report_cfg=window_report_cfg, threads=threads) as run_kwargs:
            fluxes, micros = deplete.get_microxs_and_flux(model, openmc.CellInstanceFilter(bins), chain_file=chain, energies=energies,
                path_statepoint=phase/'statepoint.h5',path_input=phase/'model.xml',run_kwargs=run_kwargs)
        prepare_activation_data(fluxes, micros, phase)
        materials = openmc.Materials()
        for r in regions:
            mat = all_mats[r['materialId']].clone()
            mat.volume, mat.name, mat.depletable = r['volumeCm3'], r['path'], True
            materials.append(mat)
        phase = output/'activation'
        phase.mkdir(exist_ok=True)
        materials.export_to_xml(phase/'materials.xml')
        status('activation', stage=2, stages=3)
        operator = deplete.IndependentOperator(materials, fluxes, micros, chain_file=chain, normalization_mode='source-rate')
        with _r2s_inventory_solver():
            deplete.PredictorIntegrator(operator,times,source_rates=rates,timestep_units='s').integrate(
                final_step=False,path=phase/'depletion_results.h5')
        results = deplete.Results(phase/'depletion_results.h5')
    rows = []
    for index, result in enumerate(results):
        for r, material in zip(regions, materials):
            activated = result.get_material(str(material.id))
            rows.append(dict(timeIndex=index, timeSeconds=float(result.time[0]), cellId=r['cell'], instance=r['instance'], path=r['path'],
                             volumeCm3=activated.volume, activityBq=activated.get_activity('Bq'),
                             decayHeatW=activated.get_decay_heat('W')))
    write_json('activation-results.json', dict(rows=rows, scheduleSeconds=times, sourceRates=rates,
               approximation='Independent activation: reaction rates from the initial neutron transport; no composition feedback',
               uncertainty='Activation inventory does not propagate Monte Carlo reaction-rate uncertainty'))
    if options['workflow'] == 'r2s':
        status('decay_photon_transport', stage=3, stages=3)
        # Use explicit, isolated OpenMC jobs for photons. Some runtime builds
        # cannot find a very short run's statepoint using their mtime heuristic
        # on a Windows-mounted WSL directory. We discover newly written files
        # directly and persist the physical photon rate beside each result.
        from neutronics_results import inspect_statepoint
        root = Path.cwd()
        photon_cells = photon_model.geometry.get_all_cells()
        stages = []
        for index in indices:
            folder = output / 'photon_transport' / f'time_{index}'
            sources, strengths, total = photon_sources(regions, [results[index].get_material(str(m.id))
                for m in materials], photon_cells, folder, output)
            stage = dict(timeIndex=index, timeSeconds=float(results[index].time[0]),
                         photonRate=total, domains=strengths)
            write_json(folder / 'photon-source.json', stage)
            if not sources:
                stage['state'] = 'zero_decay_photon_source'
                stages.append(stage)
                continue
            photon_model.settings = _photon_time_settings(photon_settings, cfg, index, stage['timeSeconds'])
            photon_model.settings.source = sources
            photon_model.settings.run_mode = 'fixed source'
            stage_cfg = copy.deepcopy(cfg)
            stage_cfg['neutronics'].update(workflow='transport', sourceRate=total)
            stage_cfg['decayPhotonNormalization'] = stage
            stage_cfg['tallies'] = [t for t in cfg.get('tallies', []) if t['id'] in photon_ids]
            write_json(folder / 'project.json', stage_cfg)
            try:
                os.chdir(folder)
                photon_model.export_to_xml()
                photon_model.export_to_model_xml()
                point = run_subprocess(photon_model, stage_cfg,
                    SimpleNamespace(threads=threads, debug=False, restart=None)).resolve()
                inspect_statepoint(point, folder / 'results', folder / 'project.json')
                stage.update(state='finished', statepoint=str(point), results=str(folder / 'results'))
            finally:
                os.chdir(root)
            stages.append(stage)
            status('decay_photon_transport', stage=3, stages=3,
                   completedPhotonTimes=len(stages), totalPhotonTimes=len(indices))
        write_json('workflow-results.json', dict(workflow='r2s', photonStages=stages,
                   statepoints=[s['statepoint'] for s in stages if 'statepoint' in s],
                   activation='activation-results.json',
                   sourceNormalization='Photon source weights sum to one; each time uses its own decay-photon rate exactly once.'))
    status('finished', stage=3, stages=3)
    return rows
