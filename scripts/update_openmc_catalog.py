"""Optional developer refresh using the installed OpenMC data definitions."""
import json
from pathlib import Path
import openmc
import openmc.data
p=Path(__file__).resolve().parents[1]/'data/tally-capabilities.json'
data=json.loads(p.read_text(encoding='utf-8'))
for mt,name in openmc.data.REACTION_NAME.items():
    data['scores'][str(mt)]=f'ENDF MT={mt}: {name}'
data['target']='OpenMC '+openmc.__version__
data['namedScores']=sum(not key.isdigit() for key in data['scores'])
data['mtScores']=sum(key.isdigit() for key in data['scores'])
p.write_text(json.dumps(data,ensure_ascii=False,indent=2),encoding='utf-8')
print('Catalog:',data['namedScores'],'named scores,',data['mtScores'],'ENDF MT entries; arbitrary valid MT input is also accepted')
