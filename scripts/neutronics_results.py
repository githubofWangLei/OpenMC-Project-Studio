"""Statepoint inspection with explicit units, volume and source normalization."""
import argparse
import csv
import itertools
import json
import math
from pathlib import Path
from runtime_support import write_json

EV_J = 1.602176634e-19


def scale_response(score, response, normalization, volume, cell_id=None):
    """Return factor/unit. Never guess volume, source rate or displacement energy."""
    rate = float(normalization.get('sourceRate', 0))
    if not math.isfinite(rate) or rate < 0:
        raise ValueError('Source rate must be finite and nonnegative')
    kind = response.get('kind', score)
    if kind == 'unknown_weighted_response':
        return 1., 'OpenMC weighted score/source', 'response_units_required'
    if kind == 'dose':
        if not volume:
            return 1., 'pSv cm3/source (volume required)', 'missing_volume'
        return (rate * 3.6e-9 / volume, 'Sv/h', '') if rate else (1 / volume, 'pSv/source', '')
    if score == 'flux':
        if not volume:
            return 1., 'particle cm/source (volume required)', 'missing_volume'
        return (rate / volume, 'cm^-2 s^-1', '') if rate else (1 / volume, 'cm^-2/source', '')
    if score in ('heating', 'heating-local', 'kappa-fission', 'fission-q-recoverable'):
        return (rate * EV_J, 'W', '') if rate else (1., 'eV/source', '')
    if score == 'damage-energy':
        dpa = normalization.get('dpa', {}).get(str(cell_id), {})
        ed, density = dpa.get('displacementEnergyEV', 0), dpa.get('atomDensityCm3', 0)
        if ed and density and volume and rate:
            return rate * .8 / (2 * float(ed) * float(density) * volume), 'NRT estimate dpa/s', ''
        return (rate, 'eV/s (damage energy)', '') if rate else (1., 'eV/source (damage energy)', '')
    if kind == 'tbr':
        return 1., 'tritons/source neutron', ''
    if score == 'current':
        return (rate, 'particles/s', '') if rate else (1., 'particles/source', '')
    reactions = {'absorption', 'fission', 'scatter', 'total', 'capture', 'H3-production', 'nu-fission', 'prompt-nu-fission', 'delayed-nu-fission'}
    if score in reactions or score.isdigit() or score.startswith('('):
        return (rate, 'reactions/s', '') if rate else (1., 'reactions/source', '')
    return 1., 'OpenMC native score/source', 'unit_requires_review'


def json_value(value):
    if hasattr(value, 'tolist'):
        value = value.tolist()
    if isinstance(value, (tuple, list)):
        return [json_value(v) for v in value]
    if isinstance(value, (int, float, str)):
        return value
    return str(value)


def normalization_volume(filters, bin_values, options, mesh_volumes):
    """Resolve a single spatial domain. A cell/mesh intersection needs its own volume."""
    import openmc
    spatial = [(f, v) for f, v in zip(filters, bin_values)
               if isinstance(f, (openmc.CellFilter, openmc.CellInstanceFilter)) or type(f) is openmc.MeshFilter]
    if len(spatial) != 1:
        return None, None, None
    f, value = spatial[0]
    cell = None
    sigma = None
    if isinstance(f, openmc.MeshFilter):
        mesh = f.mesh
        try:
            if mesh.id not in mesh_volumes:
                mesh_volumes[mesh.id] = mesh.volumes
            index = tuple(int(i)-1 for i in value)
            volume = float(mesh_volumes[mesh.id][index])
        except (AttributeError, IndexError, TypeError, RuntimeError, NotImplementedError):
            volume = None
    elif isinstance(f, openmc.CellInstanceFilter):
        cell = int(value[0])
        key = f'{cell}:{int(value[1])}'
        volume = options.get('instanceVolumes', {}).get(key)
        sigma = options.get('instanceVolumeStdCm3', {}).get(key)
    else:
        cell = int(value[0])
        volume = options.get('cellVolumes', {}).get(str(cell))
        sigma = options.get('cellVolumeStdCm3', {}).get(str(cell))
    if volume is not None and (not math.isfinite(volume) or volume <= 0):
        raise ValueError('Response volume must be finite and positive')
    if sigma is not None and (volume is None or not math.isfinite(sigma) or sigma < 0):
        raise ValueError('Volume uncertainty requires a positive volume and a finite nonnegative standard error')
    return cell, volume, sigma


def response_errors(value, transport_std, volume, volume_std, divides_by_volume):
    """First-order propagation of independent transport and volume estimates."""
    from_volume = None
    if divides_by_volume and volume_std is not None:
        from_volume = abs(value) * (volume_std / volume)
    total = math.hypot(transport_std, from_volume or 0.) if math.isfinite(transport_std) else None
    return from_volume, total


def cartesian_axes(filters, openmc, np):
    meshes = [f for f in filters if isinstance(f, openmc.MeshFilter)]
    if len(meshes) != 1 or type(meshes[0]) is not openmc.MeshFilter:
        return None
    filt = meshes[0]
    mesh = filt.mesh
    rotation = getattr(filt, 'rotation', None)
    if rotation is not None and np.any(rotation):
        return None
    if isinstance(mesh, openmc.RegularMesh) and mesh.n_dimension == 3:
        axes = [np.linspace(a, b, int(n) + 1) for a, b, n in
                zip(mesh.lower_left, mesh.upper_right, mesh.dimension)]
    elif isinstance(mesh, openmc.RectilinearMesh):
        axes = [mesh.x_grid, mesh.y_grid, mesh.z_grid]
    else:
        return None
    shift = filt.translation
    return [(axis + (shift[i] if shift is not None else 0.)).tolist()
            for i, axis in enumerate(axes)]


def inspect_statepoint(filename, output, project=None, tally_id=None, auto_vtk=True, progress=None):
    import numpy as np
    import openmc
    filename, output = Path(filename).resolve(), Path(output).resolve()
    output.mkdir(parents=True, exist_ok=True)
    # Stage-local metadata is authoritative for R2S photon source rates.
    local = filename.parent / 'project.json'
    if (filename.parent / 'photon-source.json').exists() and local.is_file():
        project = local
    cfg = json.loads(Path(project).read_text(encoding='utf-8')) if project else {}
    options = cfg.get('neutronics', {})
    mesh_volumes = {}
    configs = {int(t['id']): t for t in cfg.get('tallies', [])}
    result = dict(statepoint=str(filename), tallies=[], rows=[], displayedRowsLimit=20000,
                  normalization=options, statisticalMeaning='valueStd combines tally and supplied normalization-volume standard errors to first order, assuming independent estimates. Missing volume standard errors contribute no term. Raw std and relativeError describe the tally only. Source-rate, activation inventory and nuclear-data uncertainties are excluded.')
    if project:
        result['projectMetadata'] = str(Path(project).resolve())
    normalization = dict(options)
    if cfg.get('sourceResultTools',{}).get('sourceMode')=='plasmaMesh' and not cfg.get('decayPhotonNormalization'):
        from source_result_tools import read_plasma_normalization
        try:
            info=read_plasma_normalization(filename.parent,cfg)
            result['plasmaSourceNormalization']=info
            normalization['sourceRate']=info['effectiveRatePerSecond']
        except ValueError as exc:
            result.setdefault('warnings',[]).append(str(exc))
            normalization['sourceRate']=0.
    if cfg.get('decayPhotonNormalization'):
        result['decayPhotonNormalization'] = cfg['decayPhotonNormalization']
        result['normalizationNote'] = 'Normalized photon source; physical decay photon rate applied once. Neutron irradiation rate is not reapplied.'
    if not project:
        result.setdefault('warnings', []).append('No project metadata: physical source normalization and response definitions must be checked by the user.')
    with openmc.StatePoint(filename, autolink=False) as state:
        result.update(particles=int(state.n_particles), batches=int(state.current_batch), runMode=state.run_mode)
        if state.run_mode == 'eigenvalue':
            if (filename.parent / 'power-normalization.json').is_file():
                from solver_tasks import read_power_normalization
                try:
                    info=read_power_normalization(state,filename)
                    normalization['sourceRate']=info['sourceRate']
                    result['powerNormalization']=info
                except ValueError as exc:
                    result.setdefault('warnings',[]).append(str(exc))
                    normalization['sourceRate']=0.
            result['keff'] = dict(mean=float(state.keff.n), std=float(state.keff.s))
            result['kGeneration'] = json_value(state.k_generation)
            try:
                result['entropy'] = json_value(state.entropy)
            except KeyError:
                result['entropy'] = []
        result['normalization']=normalization
        with (output / 'tally-results.csv').open('w', encoding='utf-8-sig', newline='') as stream:
            writer = csv.DictWriter(stream, fieldnames=['tallyId', 'name', 'score', 'nuclide', 'bin', 'mean', 'std', 'relativeError', 'value', 'valueStd', 'unit', 'quality', 'cellId', 'volumeCm3','volumeStdCm3','valueStdTransport','valueStdVolume','valueRelativeError'])
            writer.writeheader()
            total = 0
            expected = sum(math.prod(t.shape) for i,t in state.tallies.items()
                           if t.num_realizations and (tally_id is None or int(i)==tally_id)) if progress else 0
            notify_at = 0
            for ident, tally in state.tallies.items():
                ident=int(ident)
                if tally_id is not None and ident != tally_id:
                    continue
                axes = cartesian_axes(tally.filters, openmc, np)
                result['tallies'].append(dict(id=ident, name=tally.name, scores=list(tally.scores),
                                              filters=[f.short_name for f in tally.filters],
                                              shape=[int(n) for n in tally.shape], meshAxesCm=axes))
                if not tally.num_realizations:
                    # A final MAGIC update can reset its internal flux tally
                    # immediately before the statepoint is written.
                    result.setdefault('warnings', []).append(f'Tally {ident} 没有统计批次，无法计算均值。')
                    continue
                mean, std = tally.mean, tally.std_dev
                enough_batches = tally.num_realizations > 1
                response = configs.get(ident, {}).get('response', {})
                if any(isinstance(f, openmc.EnergyFunctionFilter) for f in tally.filters) and response.get('kind') != 'dose':
                    response = dict(kind='unknown_weighted_response')
                ranges = [range(f.num_bins) for f in tally.filters]
                filter_bins=[getattr(f, "bins", None) for f in tally.filters]
                for flat, indices in enumerate(itertools.product(*ranges)):
                    if progress and total>=notify_at:
                        progress(total,expected)
                        notify_at=total+max(512,expected//200)
                    labels, bin_values, mesh_point, energy = [], [], None, None
                    for f, index, bins in zip(tally.filters, indices, filter_bins):
                        if isinstance(f, openmc.DistribcellFilter):
                            bin_value = (int(bins[0]), index)
                        else:
                            bin_value = bins[index] if bins is not None else index
                        if np.isscalar(bin_value):
                            bin_value = (bin_value,)
                        bin_values.append(bin_value)
                        labels.append(f.short_name + '=' + str(json_value(bin_value)))
                        if axes and type(f) is openmc.MeshFilter:
                            mesh_point = [(axis[int(n)-1] + axis[int(n)]) * .5 for axis, n in zip(axes, bin_value)]
                        if isinstance(f, openmc.EnergyFilter):
                            energy = json_value(bin_value)
                    cell_id, volume, volume_std = normalization_volume(tally.filters, bin_values, normalization, mesh_volumes)
                    for nuclide_index, nuclide in enumerate(tally.nuclides):
                        for score_index, score in enumerate(tally.scores):
                            m = float(mean[flat, nuclide_index, score_index])
                            s = float(std[flat, nuclide_index, score_index]) if enough_batches else math.nan
                            relative = abs(s / m) if m else None
                            factor, unit, warning = scale_response(score, response, normalization, volume, cell_id)
                            value, transport_std = m * factor, s * abs(factor)
                            divides_by_volume = volume is not None and not warning and (
                                score == 'flux' or response.get('kind') == 'dose' or unit == 'NRT estimate dpa/s')
                            volume_term, total_std = response_errors(value, transport_std, volume, volume_std, divides_by_volume)
                            result_relative = total_std / abs(value) if total_std is not None and value else None
                            quality = warning or ('zero_score' if m == 0 else 'insufficient_batches' if total_std is None else 'high_error' if result_relative is not None and result_relative > float(options.get('relativeErrorLimit', .1)) else 'ok')
                            row = dict(tallyId=ident, name=tally.name, score=score, nuclide=nuclide,
                                       bin='; '.join(labels), mean=m, std=s if math.isfinite(s) else None,
                                       relativeError=relative if relative is None or math.isfinite(relative) else None,
                                       value=value, valueStd=total_std, valueRelativeError=result_relative,
                                       valueStdTransport=transport_std if math.isfinite(transport_std) else None,
                                       valueStdVolume=volume_term, volumeStdCm3=volume_std,
                                       unit=unit, quality=quality, cellId=cell_id, volumeCm3=volume)
                            writer.writerow(row)
                            if len(result['rows']) < result['displayedRowsLimit']:
                                if mesh_point is not None:
                                    row['meshPoint'] = mesh_point
                                    row['otherFilters'] = '; '.join(label for f,label in zip(tally.filters,labels) if not isinstance(f,openmc.MeshFilter))
                                if energy is not None:
                                    row['energy'] = energy
                                result['rows'].append(row)
                            total += 1
                # Export mesh results without mixing scores or energy bins.
                meshes = [f for f in tally.filters if isinstance(f, openmc.MeshFilter)]
                if auto_vtk and len(meshes) == 1 and len(tally.filters) == 1:
                    mesh = meshes[0].mesh
                    datasets = {}
                    for ni, nuclide in enumerate(tally.nuclides):
                        for si, score in enumerate(tally.scores):
                            datasets[f'{nuclide}-{score}-mean'] = mean[:, ni, si]
                            datasets[f'{nuclide}-{score}-std'] = std[:, ni, si]
                    try:
                        mesh.write_data_to_vtk(output / f'tally-{ident}.vtk', datasets, volume_normalization=False)
                    except Exception as exc:
                        result.setdefault('warnings', []).append('VTK export: ' + str(exc))
            result['totalRows'] = total
    write_json(output / 'results.json', result)
    return result


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--statepoint', required=True)
    parser.add_argument('--out', required=True)
    parser.add_argument('--project')
    parser.add_argument('--tally', type=int)
    args = parser.parse_args()
    report = inspect_statepoint(args.statepoint, args.out, args.project, args.tally)
    print(f'Results read: {report["totalRows"]} bins; CSV and results.json written', flush=True)


if __name__ == '__main__':
    main()
