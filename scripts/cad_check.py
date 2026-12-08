"""Isolated, per-body trial exports through the same exporter used by the GUI."""
import json, pathlib, subprocess, sys, time, traceback, os

def write(path, data):
    path = pathlib.Path(path)
    pending = path.with_suffix('.pending')
    pending.write_text(json.dumps(data, ensure_ascii=False, indent=2), encoding='utf-8')
    pending.replace(path)

def event(row, index, total):
    print(json.dumps(dict(event='body', body=row, index=index, total=total), ensure_ascii=False), flush=True)

def run(request, result_path):
    report = request['report']
    report.update(state='running', scope='per-body', passed=False)
    rows = report['bodies']
    cancel = pathlib.Path(request['cancelFile'])
    log_dir = pathlib.Path(request['logDir']); log_dir.mkdir(parents=True, exist_ok=True)
    probe = "import sys;sys.path.insert(0,sys.argv[1]);import FreeCAD, geouned" if request['format'] != 'dagmc_h5m' else "import cad_to_dagmc, gmsh, h5py"
    try:
        test = subprocess.run([sys.executable, '-c', probe, request['vendor']], capture_output=True, timeout=45)
        if test.returncode:
            raise RuntimeError(test.stderr.decode('utf-8', errors='replace')[-3000:])
    except Exception as exc:
        for row in rows:
            if row['state'] == 'pending': row.update(state='unverified', reason='转换环境不可用：'+str(exc), advice='检查环境页的 Python 路径和转换器依赖')
        report.update(state='environment_error', error=str(exc));write(result_path, report);return 0
    for index, row in enumerate(rows, 1):
        if cancel.exists(): break
        if row['state'] != 'pending': event(row,index,len(rows));continue
        folder=pathlib.Path(request['stage'])/f'trial_{index}';folder.mkdir(parents=True,exist_ok=True)
        one={key:request[key] for key in ('format','materials','vendor','minMeshSize','maxMeshSize')}
        one.update(output=str(folder), bodies=[row])
        input_file=folder/'request.json';output_file=folder/'conversion-report.json';write(input_file,one)
        log_path=log_dir/f'body-{row["cellId"]}-{index}.log';row['logFile']=str(log_path)
        row.update(state='running',reason='转换器正在实际试转');event(row,index,len(rows));write(result_path, report)
        timed_out=False
        with log_path.open('wb') as log:
            child=subprocess.Popen([sys.executable,request['exportScript'],str(input_file),str(output_file)],cwd=folder,stdout=log,stderr=subprocess.STDOUT,creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
            begin=time.monotonic()
            while child.poll() is None:
                if cancel.exists() or time.monotonic()-begin>request.get('bodyTimeoutSeconds',180):
                    timed_out=not cancel.exists();child.kill();child.wait();break
                time.sleep(.1)
        if cancel.exists(): row.update(state='unverified',reason='用户取消，尚未完成验证',advice='重新检查该几何体');break
        conversion={}
        if output_file.exists():
            try: conversion=json.loads(output_file.read_text(encoding='utf-8'))
            except (ValueError,OSError): pass
        if child.returncode==0 and conversion.get('state')=='exported':
            row.update(state='passed',reason='所选转换器实际生成目标几何成功',advice='仍需完成整体干涉、材料及输运检查',engine=conversion.get('engine'),mapping=conversion.get('mapping',[]))
            if conversion.get('warnings'):
                row['converterWarnings']=conversion['warnings']
                row['advice']=' / '.join(conversion['warnings'])
        else:
            reason='单体试转超时，未能确定可转换性' if timed_out else conversion.get('error') or f'转换进程异常结束（退出码 {child.returncode}）'
            origin=conversion.get('failureOrigin','converter')
            row.update(state='unverified' if timed_out or not conversion or origin=='environment' else 'failed',failureOrigin=origin,reason=reason,advice='查看该对象日志；修复/简化曲面后重试，或选择另一转换路线')
        row['elapsedSeconds']=round(time.monotonic()-begin,3);event(row,index,len(rows));write(result_path,report)
    cancelled=cancel.exists()
    for row in rows:
        row.pop('step',None)
        if row['state'] in ('pending','running'): row.update(state='unverified',reason='检查被取消，尚未验证',advice='重新检查该几何体')
    report.update(state='cancelled' if cancelled else 'completed',passed=not cancelled and any(r['state']=='passed' for r in rows) and all(r['state'] in ('passed','excluded') for r in rows))
    write(result_path,report);return 0

if __name__=='__main__':
    try: sys.exit(run(json.loads(pathlib.Path(sys.argv[1]).read_text(encoding='utf-8')),sys.argv[2]))
    except Exception as error:
        traceback.print_exc();write(sys.argv[2],dict(state='failed',error=str(error),passed=False));sys.exit(1)
