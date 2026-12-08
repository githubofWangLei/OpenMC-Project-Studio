"""Recursive CSG instances, conservative bounds, and material metadata."""
from dataclasses import dataclass
from collections import defaultdict
import itertools
import numpy as np
from scipy.optimize import linprog
from editing import affine,matrix

def corners(box):return np.array(list(itertools.product(*zip(box[0],box[1]))))
def map_box(box,t):
    p=np.c_[corners(box),np.ones(8)]@t.T
    return np.array([p[:,:3].min(0),p[:,:3].max(0)])
def intersect(a,b):return np.array([np.maximum(a[0],b[0]),np.minimum(a[1],b[1])])
def empty(b):return bool(np.any(b[1]-b[0]<-1e-8))
def refs(region):return {abs(int(t)) for t in region.tokens if t.lstrip('+-').isdigit()}

def primitive_box(s,negative,box):
    k,c=s.kind,s.coeffs;b=box.copy()
    if k in ('x-plane','y-plane','z-plane'):
        b[1 if negative else 0,'xyz'.index(k[0])]=c[0]
    elif k=='plane':
        n=np.array(c[:3]);nz=np.flatnonzero(np.abs(n)>1e-12)
        if len(nz)==1:
            i=nz[0];b[1 if (negative==(n[i]>0)) else 0,i]=c[3]/n[i]
    elif negative:
        if k=='sphere':b=np.array([np.array(c[:3])-c[3],np.array(c[:3])+c[3]])
        elif k.endswith('cylinder'):
            axes=[i for i in range(3) if i!='xyz'.index(k[0])]
            b[0,axes]=np.array(c[:2])-c[2];b[1,axes]=np.array(c[:2])+c[2]
        elif k.endswith('torus'):
            radii=np.full(3,c[3]+c[5]);radii['xyz'.index(k[0])]=c[4]
            b=np.array([np.array(c[:3])-radii,np.array(c[:3])+radii])
        elif k.endswith('cone'):
            axis='xyz'.index(k[0]);radius=np.sqrt(c[3])*max(abs(box[:,axis]-c[axis]))
            for i in range(3):
                if i!=axis:b[:,i]=[c[i]-radius,c[i]+radius]
        elif k=='quadric':
            q=matrix(s);a=q[:3,:3]
            if np.linalg.eigvalsh(a).min()>1e-12:
                center=-np.linalg.solve(a,q[:3,3]);r=float(center@a@center-q[3,3])
                if r>=0:
                    radius=np.sqrt(np.maximum(0,r*np.diag(np.linalg.inv(a))))
                    b=np.array([center-radius,center+radius])
    return intersect(box,b)

def guaranteed(node,neg=False):
    if node[0]=='half':return {(-node[1] if neg else node[1])}
    if node[0]=='all':return set()
    if node[0]=='not':return guaranteed(node[1],not neg)
    a,b=guaranteed(node[1],neg),guaranteed(node[2],neg)
    conjunction=(node[0]=='and')!=neg
    return a|b if conjunction else a&b

def region_box(model,region,box):
    def walk(n,domain,neg=False):
        if empty(domain):return domain
        if n[0]=='all':return domain
        if n[0]=='half':return primitive_box(model.surfaces[abs(n[1])],(n[1]<0)!=neg,domain)
        if n[0]=='not':return walk(n[1],domain,not neg)
        conjunction=(n[0]=='and')!=neg
        if conjunction:
            return walk(n[2],walk(n[1],domain,neg),neg)
        a,b=walk(n[1],domain,neg),walk(n[2],domain,neg)
        if empty(a):return b
        if empty(b):return a
        return np.array([np.minimum(a[0],b[0]),np.maximum(a[1],b[1])])
    b=walk(region.tree,box)
    if empty(b):return b
    b=walk(region.tree,b)
    if empty(b):return b
    # Oblique planes need joint linear constraints, rather than axis-only bounds.
    rows=[];limits=[]
    for token in guaranteed(region.tree):
        s=model.surfaces[abs(token)]
        if s.kind=='plane':n=np.array(s.coeffs[:3]);d=s.coeffs[3]
        elif s.kind in ('x-plane','y-plane','z-plane'):
            n=np.eye(3)['xyz'.index(s.kind[0])];d=s.coeffs[0]
        else:continue
        sign=1 if token<0 else -1
        length=np.linalg.norm(n)
        if length:rows.append(n*sign/length);limits.append(d*sign/length)
    if rows:
        bounds=list(zip(b[0],b[1]));new=b.copy()
        for i in range(3):
            for sign in (1,-1):
                objective=np.eye(3)[i]*sign
                solution=linprog(objective,A_ub=rows,b_ub=limits,bounds=bounds,method='highs')
                if solution.status==2:return np.array([[1,1,1],[0,0,0]],float)
                if solution.success:new[0 if sign==1 else 1,i]=solution.x[i]
        b=intersect(b,new)
    return b

def default_domain(model):
    spheres=[s for s in model.surfaces.values() if s.kind=='sphere']
    if spheres:
        s=max(spheres,key=lambda s:s.coeffs[3]);c=np.array(s.coeffs[:3]);r=s.coeffs[3]*1.01
        return np.array([c-r,c+r])
    # Conservative fallback; actual instance bounds tighten this domain.
    lengths=[abs(v) for s in model.surfaces.values() for v in
             (s.coeffs[:1] if s.kind.endswith('plane') and s.kind!='plane' else [])]
    radius=max(lengths+[10])*1.2
    return np.array([[-radius]*3,[radius]*3],float)

@dataclass
class Instance:
    key: int
    cell: int
    material: str
    path: tuple
    levels: list
    box: np.ndarray

def instances(model,universe=0,include_void=False,domain=None,leaf_ids=None):
    groups=defaultdict(list)
    for sid,c in model.cells.items():groups[int(c['universe'])].append((sid,c))
    domain=default_domain(model) if domain is None else np.array(domain,float)
    result=[];stats={'candidate_instances':0,'rejected_bounds':0,'unsupported':[],'void_excluded':0}
    def visit(u,world_to_local,levels,parent_box,path,ancestors):
        if u in ancestors:raise ValueError(f'universe 循环引用：{path}')
        if u not in groups:
            stats['unsupported'].append({'path':list(path),'fill':u});return
        local_to_world=np.linalg.inv(world_to_local)
        for sid,c in groups[u]:
            is_fill='fill' in c
            if not is_fill and leaf_ids is not None and sid not in leaf_ids:continue
            material=c.get('material','void')
            if not is_fill and material=='void' and not include_void:
                stats['void_excluded']+=1;continue
            stats['candidate_instances']+=1
            local_box=region_box(model,c['_region'],map_box(parent_box,world_to_local))
            if empty(local_box):stats['rejected_bounds']+=1;continue
            box=intersect(parent_box,map_box(local_box,local_to_world))
            current=levels+[(c['_region'],world_to_local)]
            if is_fill:
                # OpenMC applies negative Euler angles to (parent point - translation).
                rotation=list(map(float,c.get('rotation','0 0 0').split()))
                if len(rotation)==9:r=np.array(rotation).reshape(3,3)
                elif len(rotation)==3:r=affine((0,0,0),[-v for v in rotation],1,(0,0,0))[:3,:3]
                else:raise ValueError(f'Cell {sid} rotation 参数数量错误')
                shift=np.array(list(map(float,c.get('translation','0 0 0').split())))
                t=np.eye(4);t[:3,:3]=r;t[:3,3]=-r@shift
                visit(int(c['fill']),t@world_to_local,current,box,path+(sid,),ancestors|{u})
            else:
                if len(material.split())!=1:raise ValueError(f'Cell {sid} 使用分布材料，尚不能唯一分配实例材料')
                result.append(Instance(len(result)+1,sid,material,path+(sid,),current,box))
    visit(universe,np.eye(4),[],domain,(),set())
    stats['bounded_instances']=len(result)
    return result,stats

def evaluate_levels(model,levels,points,override=None):
    total=np.full(len(points),-np.inf)
    for level,(region,t) in enumerate(levels):
        local=points@t[:3,:3].T+t[:3,3]
        values={sid:model.surfaces[sid].evaluate(*local.T) for sid in refs(region)}
        if override and override[0]==level:values[override[1]]=np.full(len(points),override[2])
        field=region.signed(values,(len(points),))
        total=np.maximum(total,field)
    return total
