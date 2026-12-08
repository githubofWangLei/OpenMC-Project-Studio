"""Durable run identity and progress for both OpenMC execution backends."""
import datetime
import hashlib
import json
import os
import re
import subprocess
import shutil
import time
from pathlib import Path
from neutronics import digest


def write_json(path, data):
    target = Path(path)
    temp = target.with_name(target.name + '.tmp')
    temp.write_text(json.dumps(data, ensure_ascii=False, indent=2, allow_nan=False), encoding='utf-8')
    for attempt in range(5):
        try:
            temp.replace(target)
            return
        except PermissionError:
            if attempt==4: raise
            time.sleep(.025*(attempt+1))


def status(state, **values):
    try:
        write_json('engine-status.json', dict(state=state, updated=datetime.datetime.now(datetime.timezone.utc).isoformat(), **values))
    except PermissionError:
        # A temporarily locked progress record on a Windows mount must not
        # interrupt transport or tally extraction. The next update retries.
        if state in ('finished','failed','exported','stopped','checked'):
            raise


def begin_manifest(cfg, args):
    import openmc
    files = {}
    from itertools import chain
    for path in chain(Path('.').iterdir(), Path('assets').rglob('*')):
        if path.is_file() and (path.parent == Path('.') and path.suffix in ('.xml', '.json', '.py') or 'assets' in path.parts):
            if path.name not in ('engine-status.json', 'control.json', 'run-manifest.json'):
                if path.stat().st_size >= 8*1024*1024:
                    status('preparing', phase='校验输入文件 '+path.name)
                files[str(path)] = dict(size=path.stat().st_size, sha256=digest(path))
    data = dict(schema=1, application='OpenMC Project Studio', version='0.23.0',
                runId=Path.cwd().name, started=datetime.datetime.now(datetime.timezone.utc).isoformat(),
                state='preparing', openmc=openmc.__version__, command=vars(args), inputs=files,
                inputDigest=hashlib.sha256(json.dumps(files, sort_keys=True).encode()).hexdigest(),
                crossSections=os.environ.get('OPENMC_CROSS_SECTIONS') or cfg.get('crossSections', ''))
    xs = Path(data['crossSections'])
    if xs.is_file():
        data['crossSectionsIndexSha256'] = digest(xs)
    write_json('run-manifest.json', data)
    return data


def finish_manifest(state, **extra):
    path = Path('run-manifest.json')
    data = json.loads(path.read_text(encoding='utf-8')) if path.exists() else {}
    data.update(state=state, ended=datetime.datetime.now(datetime.timezone.utc).isoformat(), **extra)
    data['statepoints'] = [str(p) for p in Path('.').rglob('statepoint*.h5')]
    write_json(path, data)


def run_subprocess(model, cfg, args):
    before = {p.resolve(): (p.stat().st_mtime_ns, p.stat().st_size) for p in Path('.').glob('statepoint*.h5')}
    executable = os.environ.get('OMCP_OPENMC') or cfg.get('openmc') or 'openmc'
    command = [executable, '-s', str(args.threads)]
    if args.debug:
        command.append('-g')
    if args.restart:
        command += ['-r', str(Path(args.restart).resolve())]
    ranks = int(cfg.get('neutronics', {}).get('mpiRanks', 1))
    if ranks > 1:
        command = ['mpiexec', '-n', str(ranks)] + command
    if os.name=='posix' and shutil.which('stdbuf'):
        command=['stdbuf','-oL','-eL',*command]
    status('initializing', batch=0, batches=model.settings.batches)
    # OpenMC's line stream is retained on disk and forwarded to Qt. No fabricated
    # percentage is shown while initialization or result writing is underway.
    with open('transport.log', 'w', encoding='utf-8') as log:
        process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                   text=True, errors='replace', bufsize=1)
        batch = 0
        diagnostics=[]
        last_data_notice=0.
        for line in process.stdout:
            print(line, end='', flush=True)
            log.write(line)
            log.flush()
            if line.strip(): diagnostics=(diagnostics+[line.strip()])[-12:]
            if 'Writing summary.h5' in line:
                status('initializing',phase='写入几何摘要 summary.h5',writing='summary.h5')
            elif line.lstrip().startswith('Reading ') and time.monotonic()-last_data_notice>1.:
                last_data_notice=time.monotonic()
                status('initializing',phase='载入模型与核数据 · '+line.strip()[:90])
            match = re.search(r'Simulating batch\s+(\d+)', line, re.IGNORECASE)
            if not match and model.settings.run_mode == 'eigenvalue':
                match = re.match(r'\s*(\d+)/(?:\d+)\s+[-+0-9.]', line)
            if match:
                batch = int(match.group(1))
                status('running', phase=f'OpenMC 正在输运第 {batch} 批 · 已完成', batch=max(0,batch-1), batches=model.settings.batches)
            if 'Creating state point' in line or 'Writing statepoint' in line:
                name=re.search(r'(statepoint\.\d+\.h5)',line)
                status('writing_results',phase='写入 statepoint',writing=name[1] if name else '',batch=batch,batches=model.settings.batches)
        code = process.wait()
    if code:
        raise RuntimeError(f'OpenMC 退出码 {code}。'+'\n'.join(diagnostics)+'\n详见 transport.log')
    statepoints = [p for p in Path('.').glob('statepoint*.h5')
                   if before.get(p.resolve()) != (p.stat().st_mtime_ns, p.stat().st_size)]
    if not statepoints:
        raise RuntimeError('OpenMC exited successfully but produced no statepoint')
    status('writing_results', batch=batch, batches=model.settings.batches)
    return max(statepoints, key=lambda p: p.stat().st_mtime)


def verify_magic_windows(path, previous, settings):
    """Validate this run's regular-mesh window and count usable phase-space bins."""
    import h5py
    import numpy as np
    if not path.is_file() or (path.stat().st_mtime_ns,path.stat().st_size)==previous:
        raise ValueError('本次 MAGIC 任务没有生成新的 weight_windows.h5。')
    mesh=settings['mesh']
    with h5py.File(path,'r') as data:
        if data.attrs.get('filetype') not in ('weight_windows',b'weight_windows'):
            raise ValueError('权窗文件格式无效。')
        for group in data['weight_windows'].values():
            particle=group['particle_type'][()]
            if isinstance(particle,bytes):particle=particle.decode()
            if particle!=settings.get('particle','neutron'):continue
            spatial=data['meshes'][f"mesh {int(group['mesh'][()])}"]
            dims=spatial['dimension'][()].tolist()
            if (dims!=list(mesh['dimension']) or
                not np.allclose(spatial['lower_left'][()],mesh['lower_left'],rtol=1e-12,atol=1e-12) or
                not np.allclose(spatial['upper_right'][()],mesh['upper_right'],rtol=1e-12,atol=1e-12)):continue
            energy=group['energy_bounds'][()]
            expected=settings.get('energyBounds')
            if expected and (len(energy)!=len(expected) or not np.allclose(energy,expected,rtol=1e-12,atol=0)):continue
            low,high=group['lower_ww_bounds'][()],group['upper_ww_bounds'][()]
            if (low.shape!=high.shape or low.size!=int(np.prod(dims))*(len(energy)-1) or
                not np.isfinite(low).all() or not np.isfinite(high).all() or np.any(high[low>0]<low[low>0])):
                raise ValueError('权窗上下限数组与所选网格或能群不一致。')
            active=int(np.count_nonzero(low>0))
            if not active:raise ValueError('权窗中没有正下限，请核对粒子、网格与源的覆盖并检查采样统计。')
            return dict(path=path.name,particle=particle,dimension=dims,energyBounds=energy.tolist(),
                        positiveBins=active,totalBins=int(low.size))
    raise ValueError('新生成的权窗与任务指定的粒子、网格范围或能群不匹配。')


def check_restart(path, cfg):
    """Require source bank and matching physics inputs; only batch target changes."""
    import h5py
    path = Path(path).resolve()
    if not path.is_file():
        raise ValueError('Restart statepoint is missing')
    with h5py.File(path, 'r') as data:
        if cfg['mode'] == 'eigenvalue':
            present = data.attrs.get('source_present')
            if present is None and 'source_present' in data:
                present = data['source_present'][()]
            bank = data.get('source_bank')
            if not present or bank is None or bank.size == 0:
                raise ValueError('Restart file has no embedded source bank')
        current = int(data['current_batch'][()])
    if cfg['batches'] <= current:
        raise ValueError('Target batches must exceed the checkpoint current batch')
    previous = path.parent / 'project.json'
    if not previous.is_file():
        raise ValueError('Checkpoint needs its original project.json for compatibility checking')
    old = json.loads(previous.read_text(encoding='utf-8'))
    # Compare effective XML rather than CAD cache metadata and GUI fields.
    for name in ('geometry.xml', 'materials.xml', 'tallies.xml'):
        before, after = path.parent / name, Path(name)
        if before.exists() != after.exists() or before.exists() and digest(before) != digest(after):
            raise ValueError('Restart rejected: changed ' + name)
    def restart_settings(filename):
        from lxml import etree
        root=etree.parse(str(filename),etree.XMLParser(remove_blank_text=True,resolve_entities=False,no_network=True)).getroot()
        # The target batch and the paths/cadence for writing results may change on continuation.
        for node in root.xpath('batches|state_point|source_point|output/path'):
            node.getparent().remove(node)
        return etree.tostring(root,method='c14n')
    before,after=path.parent/'settings.xml',Path('settings.xml')
    if not before.is_file() or not after.is_file() or restart_settings(before)!=restart_settings(after):
        raise ValueError('Restart rejected: effective OpenMC settings differ from checkpoint')
    for key in ('particles', 'mode', 'seed', 'inactive', 'sources', 'sourceDefinition', 'settingsOverrides', 'crossSections'):
        if old.get(key) != cfg.get(key):
            raise ValueError('Restart rejected: changed ' + key)
    # GUI source-rate normalization may change without changing sampled physics;
    # variance reduction, actual volumes and activation options may not.
    for key in ('variance', 'entropyMesh', 'cellVolumes', 'normalizeSourceWeights', 'workflow'):
        if old.get('neutronics', {}).get(key) != cfg.get('neutronics', {}).get(key):
            raise ValueError('Restart rejected: changed neutronics.' + key)
    return str(path)
