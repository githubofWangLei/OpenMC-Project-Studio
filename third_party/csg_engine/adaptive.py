"""Conservative interval-guided refinement for narrow boundary patches."""
import numpy as np
from editing import matrix
from scene import refs,evaluate_levels
from vtkmodules.util.numpy_support import vtk_to_numpy

def square(lo,hi):return np.where((lo<=0)&(hi>=0),0,np.minimum(lo*lo,hi*hi)),np.maximum(lo*lo,hi*hi)
def surface_interval(s,lo,hi):
    k,c=s.kind,s.coeffs
    if k.endswith('torus'):
        a='xyz'.index(k[0]);others=[i for i in range(3) if i!=a]
        low,high=square(lo[:,a]-c[a],hi[:,a]-c[a]);low/=c[4]**2;high/=c[4]**2
        radial=[square(lo[:,i]-c[i],hi[:,i]-c[i]) for i in others]
        rlo=np.sqrt(sum(r[0] for r in radial))-c[3];rhi=np.sqrt(sum(r[1] for r in radial))-c[3]
        v,w=square(rlo,rhi);return low+v/c[5]**2-1,high+w/c[5]**2-1
    q=matrix(s);lower=np.full(len(lo),q[3,3]);upper=lower.copy()
    for i in range(3):
        a,b=square(lo[:,i],hi[:,i]);a*=q[i,i];b*=q[i,i]
        lower+=np.minimum(a,b);upper+=np.maximum(a,b)
        a=lo[:,i]*2*q[i,3];b=hi[:,i]*2*q[i,3]
        lower+=np.minimum(a,b);upper+=np.maximum(a,b)
        for j in range(i+1,3):
            v=np.array([lo[:,i]*lo[:,j],lo[:,i]*hi[:,j],hi[:,i]*lo[:,j],hi[:,i]*hi[:,j]])*2*q[i,j]
            lower+=v.min(0);upper+=v.max(0)
    return lower,upper

def level_interval(model,levels,lo,hi,override):
    n=len(lo);out=(np.full(n,-np.inf),np.full(n,-np.inf))
    for level,(region,t) in enumerate(levels):
        center=(lo+hi)/2@t[:3,:3].T+t[:3,3];extent=(hi-lo)/2@abs(t[:3,:3]).T
        values={sid:surface_interval(model.surfaces[sid],center-extent,center+extent) for sid in refs(region)}
        if level==override[0]:values[override[1]]=(np.full(n,override[2]),np.full(n,override[2]))
        def walk(node):
            if node[0]=='all':return np.full(n,-1.),np.full(n,-1.)
            if node[0]=='half':
                a,b=values[abs(node[1])];return (-b,-a) if node[1]>0 else (a,b)
            if node[0]=='not':
                a,b=walk(node[1]);return -b,-a
            a,b=walk(node[1]),walk(node[2]);op=np.maximum if node[0]=='and' else np.minimum
            return op(a[0],b[0]),op(a[1],b[1])
        v=walk(region.tree);out=(np.maximum(out[0],v[0]),np.maximum(out[1],v[1]))
    return out

def project(surface,points):
    p=points.copy()
    if surface.kind.endswith('torus'):
        for _ in range(3):
            f=surface.evaluate(*p.T);eps=1e-4
            grad=np.stack([(surface.evaluate(*(p+np.eye(3)[i]*eps).T)-surface.evaluate(*(p-np.eye(3)[i]*eps).T))/(2*eps) for i in range(3)],axis=1)
            p-=f[:,None]*grad/np.maximum(np.sum(grad*grad,axis=1)[:,None],1e-30)
    else:
        q=matrix(surface)
        for _ in range(3):
            f=surface.evaluate(*p.T);grad=2*(p@q[:3,:3].T+q[:3,3])
            p-=f[:,None]*grad/np.maximum(np.sum(grad*grad,axis=1)[:,None],1e-30)
    return p

def refine(model,instance,level,sid,patch,maxdepth=7):
    local=vtk_to_numpy(patch.GetPoints().GetData());t=instance.levels[level][1];inv=np.linalg.inv(t)
    points=local@inv[:3,:3].T+inv[:3,3]
    faces=vtk_to_numpy(patch.GetPolys().GetData()).reshape(-1,4)[:,1:]
    triangles=points[faces];kept=[]
    for depth in range(maxdepth+1):
        if not len(triangles):break
        flat=triangles.reshape(-1,3)
        a=evaluate_levels(model,instance.levels,flat,(level,sid,-1e30))
        b=evaluate_levels(model,instance.levels,flat,(level,sid,1e30))
        active=np.minimum(np.maximum(a,-b),np.maximum(b,-a)).reshape(-1,3)
        found=np.any(active<=0,axis=1)
        if np.any(found):kept.append(triangles[found])
        uncertain=triangles[~found]
        if not len(uncertain) or depth==maxdepth:break
        lo=uncertain.min(1);hi=uncertain.max(1)
        al,ah=level_interval(model,instance.levels,lo,hi,(level,sid,-1e30))
        bl,bh=level_interval(model,instance.levels,lo,hi,(level,sid,1e30))
        lower=np.minimum(np.maximum(al,-bh),np.maximum(bl,-ah))
        uncertain=uncertain[lower<=1e-9]
        if not len(uncertain):break
        if len(uncertain)>150000:break
        a,b,c=uncertain[:,0],uncertain[:,1],uncertain[:,2]
        mids=np.concatenate([(a+b)/2,(b+c)/2,(c+a)/2])
        mids_local=mids@t[:3,:3].T+t[:3,3]
        mids_local=project(model.surfaces[sid],mids_local)
        mids=mids_local@inv[:3,:3].T+inv[:3,3]
        ab,bc,ca=np.split(mids,3)
        triangles=np.concatenate([np.stack([a,ab,ca],1),np.stack([ab,b,bc],1),np.stack([ca,bc,c],1),np.stack([ab,bc,ca],1)])
    return np.concatenate(kept) if kept else np.zeros((0,3,3))
