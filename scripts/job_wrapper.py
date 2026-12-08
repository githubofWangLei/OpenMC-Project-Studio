"""Own a Linux process group so Stop cancels OpenMC and its children in WSL."""
from datetime import datetime
import json, os, pathlib, subprocess, sys
token, record, *args=sys.argv[1:]
path=pathlib.Path(record)
if os.name!='nt' and os.getpgrp()!=os.getpid():os.setsid()
path.write_text(json.dumps(dict(token=token,pid=os.getpid())),encoding='utf-8')
try:
    with open('session.log','a',encoding='utf-8') as log:
        child=subprocess.Popen([sys.executable,'-u']+args,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,errors='replace',bufsize=1)
        for line in child.stdout:
            if line.strip():
                timestamp = datetime.now().astimezone().strftime('[%Y-%m-%d %H:%M:%S %z]')
                message = line.rstrip('\r\n')
                log.write(f'{timestamp} {message}\n')
                log.flush()
                print(line, end='', flush=True)
        code=child.wait()
finally:
    path.unlink(missing_ok=True)
sys.exit(code)
