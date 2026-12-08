"""Surface-first CSG tessellation: no voxel blocks and no artificial box caps."""
import numpy as np
from vtkmodules.vtkCommonCore import vtkPoints
from vtkmodules.vtkCommonDataModel import vtkPolyData,vtkCellArray,vtkImageData
from vtkmodules.vtkFiltersCore import vtkClipPolyData,vtkFlyingEdges3D,vtkAppendPolyData,vtkPolyDataNormals
from vtkmodules.vtkFiltersGeneral import vtkTransformPolyDataFilter
from vtkmodules.vtkCommonTransforms import vtkTransform
from vtkmodules.util.numpy_support import numpy_to_vtk,numpy_to_vtkIdTypeArray,vtk_to_numpy
from scene import instances,refs,map_box,evaluate_levels,corners
from editing import matrix

def interval_surface(s,box):
    """Conservative range, including interior extrema, for surface pruning."""
    lo,hi=box;c=s.coeffs;k=s.kind
    def square(a,b):return (0 if a<=0<=b else min(a*a,b*b),max(a*a,b*b))
    if k.endswith('torus'):
        axis='xyz'.index(k[0]);other=[i for i in range(3) if i!=axis]
        axial=np.array(square(lo[axis]-c[axis],hi[axis]-c[axis]))/c[4]**2
        radial=sum((np.array(square(lo[i]-c[i],hi[i]-c[i])) for i in other))
        radial=np.sqrt(radial)-c[3]
        return axial+np.array(square(*radial))/c[5]**2-1
    q=matrix(s);bounds=np.zeros(2)
    for i in range(3):
        term=np.array(square(lo[i],hi[i]))*q[i,i];bounds+=np.sort(term)
        term=np.array([lo[i],hi[i]])*2*q[i,3];bounds+=np.sort(term)
        for j in range(i+1,3):
            products=[a*b for a in (lo[i],hi[i]) for b in (lo[j],hi[j])]
            term=np.array([min(products),max(products)])*2*q[i,j];bounds+=np.sort(term)
    return bounds+q[3,3]

def poly_grid(points):
    nu,nv,_=points.shape
    a=np.arange((nu-1)*(nv-1));i=a//(nv-1);j=a%(nv-1);v=i*nv+j
    faces=np.concatenate([np.c_[v,v+nv,v+1],np.c_[v+1,v+nv,v+nv+1]])
    p=vtkPolyData();pts=vtkPoints();pts.SetData(numpy_to_vtk(points.reshape(-1,3),deep=True));p.SetPoints(pts)
    cells=vtkCellArray();cells.SetCells(len(faces),numpy_to_vtkIdTypeArray(np.c_[np.full(len(faces),3),faces].astype(np.int64).ravel(),deep=True));p.SetPolys(cells)
    return p

def angular_range(lo,hi):
    """Smallest safe angular arc of a rectangle viewed from the origin."""
    lo=np.array(lo);hi=np.array(hi)
    if np.all(lo<=0) and np.all(hi>=0):return 0.,2*np.pi
    center=(lo+hi)/2;angle=np.arctan2(center[1],center[0])
    p=np.array([[lo[0],lo[1]],[lo[0],hi[1]],[hi[0],lo[1]],[hi[0],hi[1]]])
    a=np.arctan2(p[:,1],p[:,0]);a=angle+(a-angle+np.pi)%(2*np.pi)-np.pi
    return float(a.min()-1e-7),float(a.max()+1e-7)

def surface_patch(s,box,resolution):
    k,c=s.kind,s.coeffs;n=max(16,int(resolution));lo,hi=box
    if k in ('x-plane','y-plane','z-plane','plane'):
        if k=='plane':normal=np.array(c[:3],float);d=c[3]
        else:normal=np.eye(3)['xyz'.index(k[0])];d=c[0]
        length=np.linalg.norm(normal)
        if not length:raise ValueError(f'曲面 {s.id} 平面法向为零')
        normal/=length;d/=length
        helper=np.eye(3)[np.argmin(abs(normal))];u=np.cross(normal,helper);u/=np.linalg.norm(u);v=np.cross(normal,u)
        origin=normal*d;projections=corners(box)-origin
        ua=projections@u;va=projections@v
        uu,vv=np.meshgrid(np.linspace(ua.min(),ua.max(),max(8,n//2)),np.linspace(va.min(),va.max(),max(8,n//2)),indexing='ij')
        return poly_grid(origin+uu[...,None]*u+vv[...,None]*v)
    if k=='quadric':
        axes=[np.linspace(lo[i],hi[i],max(24,n//2)) for i in range(3)]
        x,y,z=np.meshgrid(*axes,indexing='ij',sparse=True)
        data=np.broadcast_to(s.evaluate(x,y,z),tuple(len(a) for a in axes)).astype(np.float32)
        image=vtkImageData();image.SetDimensions(*data.shape);image.SetOrigin(*lo);image.SetSpacing(*((hi-lo)/(np.array(data.shape)-1)))
        image.GetPointData().SetScalars(numpy_to_vtk(data.ravel(order='F'),deep=True))
        contour=vtkFlyingEdges3D();contour.SetInputData(image);contour.SetValue(0,0);contour.Update()
        out=vtkPolyData();out.DeepCopy(contour.GetOutput());return out
    if k=='sphere':
        theta=np.linspace(*angular_range(lo[:2]-c[:2],hi[:2]-c[:2]),n+1)
        phi=np.linspace(np.arccos(np.clip((hi[2]-c[2])/c[3],-1,1)),np.arccos(np.clip((lo[2]-c[2])/c[3],-1,1)),n//2+1);t,p=np.meshgrid(theta,phi,indexing='ij')
        return poly_grid(np.array(c[:3])+c[3]*np.stack([np.cos(t)*np.sin(p),np.sin(t)*np.sin(p),np.cos(p)],axis=-1))
    axis='xyz'.index(k[0]);other=[i for i in range(3) if i!=axis]
    center=np.array(c[:2] if k.endswith('cylinder') else np.array(c[:3])[other])
    theta=np.linspace(*angular_range(lo[other]-center,hi[other]-center),n+1)
    if k.endswith('torus'):
        radial_lo=np.maximum(np.maximum(lo[other]-center,center-hi[other]),0)
        radial_hi=np.maximum(abs(lo[other]-center),abs(hi[other]-center))
        qlo=[(np.linalg.norm(radial_lo)-c[3])/c[5],(lo[axis]-c[axis])/c[4]]
        qhi=[(np.linalg.norm(radial_hi)-c[3])/c[5],(hi[axis]-c[axis])/c[4]]
        t,p=np.meshgrid(theta,np.linspace(*angular_range(qlo,qhi),n//2+1),indexing='ij')
        pts=np.zeros(t.shape+(3,));pts[...,axis]=c[axis]+c[4]*np.sin(p)
        for i,trig in zip(other,[np.cos(t),np.sin(t)]):pts[...,i]=c[i]+(c[3]+c[5]*np.cos(p))*trig
    else:
        t,h=np.meshgrid(theta,np.linspace(lo[axis],hi[axis],max(8,n//2)),indexing='ij')
        pts=np.zeros(t.shape+(3,));pts[...,axis]=h
        center=c[:2] if k.endswith('cylinder') else np.array(c[:3])[other]
        radius=c[2] if k.endswith('cylinder') else np.sqrt(c[3])*abs(h-c[axis])
        for i,offset,trig in zip(other,center,[np.cos(t),np.sin(t)]):pts[...,i]=offset+radius*trig
    return poly_grid(pts)

def instance_mesh(model,instance,resolution,adaptive=False):
    parts=[];scale=max(float(np.max(instance.box[1]-instance.box[0])),1)
    # Expand an inferred bound slightly, but evaluate actual regions throughout.
    world_box=instance.box+np.array([[-1]*3,[1]*3])*scale*1e-6
    for level,(region,t) in enumerate(instance.levels):
        local_box=map_box(world_box,t)
        for sid in sorted(refs(region)):
            surface=model.surfaces[sid]
            interval=interval_surface(surface,local_box)
            if interval[0]>1e-7 or interval[1]<-1e-7:continue
            patch=surface_patch(surface,local_box,resolution)
            if not patch.GetNumberOfPoints():continue
            if adaptive:
                from adaptive import refine
                triangles=refine(model,instance,level,sid,patch)
                if not len(triangles):continue
                patch=vtkPolyData();vertices=vtkPoints();vertices.SetData(numpy_to_vtk(triangles.reshape(-1,3),deep=True));patch.SetPoints(vertices)
                cells=vtkCellArray();indices=np.arange(len(triangles)*3).reshape(-1,3)
                cells.SetCells(len(triangles),numpy_to_vtkIdTypeArray(np.c_[np.full(len(triangles),3),indices].astype(np.int64).ravel(),deep=True));patch.SetPolys(cells)
                # Adaptive triangles have already been transformed to world coordinates.
                transform=np.eye(4)
            else:transform=np.linalg.inv(t)
            local=vtk_to_numpy(patch.GetPoints().GetData());inv=transform
            points=local@inv[:3,:3].T+inv[:3,3]
            # A boundary is active precisely when the two halfspaces give different membership.
            negative=evaluate_levels(model,instance.levels,points,(level,sid,-1e30))
            positive=evaluate_levels(model,instance.levels,points,(level,sid,1e30))
            active=np.minimum(np.maximum(negative,-positive),np.maximum(positive,-negative))
            # Cut patches to their conservative box without creating a closing face.
            active=np.maximum(active,np.max(np.maximum(world_box[0]-points,points-world_box[1]),axis=1))
            vertices=vtkPoints();vertices.SetData(numpy_to_vtk(points,deep=True));patch.SetPoints(vertices)
            patch.GetPointData().SetScalars(numpy_to_vtk(active.astype(np.float64),deep=True))
            clip=vtkClipPolyData();clip.SetInputData(patch);clip.SetValue(0);clip.InsideOutOn();clip.Update()
            if clip.GetOutput().GetNumberOfCells():
                piece=vtkPolyData();piece.DeepCopy(clip.GetOutput());piece.GetPointData().SetScalars(None);parts.append(piece)
    append=vtkAppendPolyData()
    for p in parts:append.AddInputData(p)
    if not parts:return vtkPolyData()
    append.Update()
    normals=vtkPolyDataNormals();normals.SetInputConnection(append.GetOutputPort());normals.SplittingOff();normals.ConsistencyOn();normals.Update()
    out=vtkPolyData();out.DeepCopy(normals.GetOutput());return out

def build_scene(model,universe=0,resolution=64,include_void=False,material=None,ids=None,progress=None):
    leaves,stats=instances(model,universe,include_void,leaf_ids=ids)
    selected=[inst for inst in leaves if (material is None or inst.material==material) and (ids is None or inst.cell in ids)]
    result=[];missing=[]
    for index,inst in enumerate(selected):
        poly=instance_mesh(model,inst,resolution)
        empty_audit=None
        if not poly.GetNumberOfCells():
            from audit_empty import audit
            from dataclasses import replace
            empty_audit=audit(model,inst)
            if not empty_audit['status'].startswith('proven_empty'):
                tight=replace(inst,box=np.array(empty_audit.get('box',inst.box)))
                poly=instance_mesh(model,tight,max(192,resolution))
        if poly.GetNumberOfCells():result.append((inst,poly))
        else:
            missing.append({'cell':inst.cell,'path':list(inst.path),'material':inst.material,**empty_audit})
        if progress:progress(index+1,len(selected))
    stats.update(selected_instances=len(selected),rendered_instances=len(result),empty_mesh_instances=missing,
                 proven_empty_instances=[i for i in missing if i.get('status','').startswith('proven_empty')],
                 unresolved_instances=[i for i in missing if not i.get('status','').startswith('proven_empty')],
                 triangles=sum(poly.GetNumberOfCells() for _,poly in result),resolution=resolution)
    return result,stats
