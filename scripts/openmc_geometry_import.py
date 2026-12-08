"""Evaluate an explicitly selected OpenMC Python model in a worker process.
This is not a sandbox. Transport entry points are disabled for geometry import.
"""
import json, os, pathlib, sys, traceback
import openmc
request_args=sys.argv[1:]

def main():
 source=pathlib.Path(request_args[0]).resolve();out=pathlib.Path(request_args[1]).resolve();out.mkdir(parents=True,exist_ok=True)
 sys.path.insert(0,str(source.parent));os.chdir(source.parent);sys.argv=[str(source)]
 def no_transport(*args,**kwargs):raise RuntimeError('Transport execution is disabled during geometry import')
 openmc.run=no_transport;openmc.Model.run=no_transport
 if hasattr(openmc,'lib'):
  for key in ('init','run','next_batch'):
   if hasattr(openmc.lib,key):setattr(openmc.lib,key,no_transport)
 captured=[];original=openmc.Geometry.export_to_xml
 def no_model_transport(self,*args,**kwargs):
  captured.append(self.geometry);return no_transport()
 openmc.Model.run=no_model_transport
 def capture(self,*args,**kwargs):
  captured.append(self);return original(self,out/'geometry.xml')
 openmc.Geometry.export_to_xml=capture
 def capture_model(self,*args,**kwargs):return capture(self.geometry)
 openmc.Model.export_to_xml=capture_model;openmc.Model.export_to_model_xml=capture_model
 namespace={'__name__':'__main__','__file__':str(source)};execution_error=None
 try:exec(compile(source.read_bytes(),str(source),'exec'),namespace)
 except Exception as exc:execution_error=str(exc)
 geometry=next((v.geometry for v in namespace.values() if isinstance(v,openmc.Model)),None)
 if geometry is None:geometry=next((v for v in namespace.values() if isinstance(v,openmc.Geometry)),None)
 if geometry is None and captured:geometry=captured[-1]
 if execution_error and execution_error!='Transport execution is disabled during geometry import':raise ValueError('Python model failed before import completed: '+execution_error)
 if geometry is None:raise ValueError('No OpenMC Geometry/Model or geometry export found. '+str(execution_error or ''))
 if isinstance(geometry.root_universe,openmc.DAGMCUniverse):return dict(ok=True,dagmc=str(pathlib.Path(geometry.root_universe.filename).resolve()),executedPython=True)
 if any(isinstance(c.fill,openmc.DAGMCUniverse) for c in geometry.get_all_cells().values()):raise ValueError('Python model contains DAGMCUniverse; import its H5M directly')
 original(geometry,out/'geometry.xml');materials=geometry.get_all_materials()
 if materials:openmc.Materials(list(materials.values())).export_to_xml(out/'materials.xml')
 return dict(ok=True,geometry=str(out/'geometry.xml'),warning=execution_error or '',executedPython=True)

if __name__=='__main__':
 try:result=main()
 except Exception as exc:traceback.print_exc();result=dict(ok=False,error=str(exc))
 pathlib.Path(request_args[2]).write_text(json.dumps(result),encoding='utf-8')
