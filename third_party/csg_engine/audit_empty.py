"""Conservative audit of candidates with no visible surface mesh."""
import numpy as np
from scipy.optimize import linprog
from scene import guaranteed,evaluate_levels
from adaptive import level_interval

def mandatory_in_box(model,region,t,box):
    from adaptive import surface_interval
    center=box.mean(0)@t[:3,:3].T+t[:3,3];extent=(box[1]-box[0])/2@abs(t[:3,:3]).T
    values={sid:surface_interval(model.surfaces[sid],(center-extent)[None,:],(center+extent)[None,:]) for sid in
            {abs(int(s)) for s in region.tokens if s.lstrip('+-').isdigit()}}
    def walk(n):
        if n[0]=='all':return -1.,-1.,set()
        if n[0]=='half':
            lo,hi=values[abs(n[1])];lo,hi=float(lo[0]),float(hi[0])
            if n[1]>0:lo,hi=-hi,-lo
            return lo,hi,{n[1]}
        if n[0]=='not':
            # Standard guaranteed() already handles complement; keep conservative here.
            return -np.inf,np.inf,guaranteed(n)
        a,b=walk(n[1]),walk(n[2])
        if n[0]=='and':return max(a[0],b[0]),max(a[1],b[1]),a[2]|b[2]
        if a[0]>0:return b
        if b[0]>0:return a
        return min(a[0],b[0]),min(a[1],b[1]),a[2]&b[2]
    return walk(region.tree)[2]

def relational_quadric_proof(model,instance,box):
    from editing import matrix
    positive=[];negative=[];rows=[];limits=[]
    for region,t in instance.levels:
        for token in mandatory_in_box(model,region,t,box):
            s=model.surfaces[abs(token)]
            if s.kind.endswith('torus'):continue
            q=t.T@matrix(s)@t
            (positive if token>0 else negative).append((token,q))
            if np.max(abs(q[:3,:3]))<1e-14:
                sign=1 if token<0 else -1
                rows.append(2*q[:3,3]*sign);limits.append(-q[3,3]*sign)
    for p,qp in positive:
        for n,qn in negative:
            if np.max(abs(qn[:3,:3]))<1e-14:continue
            index=np.unravel_index(np.argmax(abs(qn[:3,:3])),(3,3))
            ratio=qp[index]/qn[index]
            if ratio<=0 or not np.allclose(qp[:3,:3],ratio*qn[:3,:3],rtol=0,atol=1e-12):continue
            difference=qp-ratio*qn;linear=2*difference[:3,3]
            result=linprog(-linear,A_ub=rows if rows else None,b_ub=limits if rows else None,bounds=list(zip(box[0],box[1])),method='highs')
            if result.success:
                magnitude=np.maximum(abs(box[0]),abs(box[1]))
                quadratic_error=float(np.sum(abs(difference[:3,:3])*magnitude[:,None]*magnitude[None,:]))
                upper=-result.fun+difference[3,3]+quadratic_error
                if upper< -1e-8:return {'status':'proven_empty_quadric_dominance','outside_surface':p,'inside_surface':-n,'difference_upper_bound':float(upper)}
    return None

def joint_box(model,instance):
    rows=[];limits=[];box=instance.box.copy()
    for region,t in instance.levels:
        for token in guaranteed(region.tree):
            s=model.surfaces[abs(token)]
            if s.kind=='plane':n=np.array(s.coeffs[:3]);d=s.coeffs[3]
            elif s.kind in ('x-plane','y-plane','z-plane'):n=np.eye(3)['xyz'.index(s.kind[0])];d=s.coeffs[0]
            else:continue
            sign=1 if token<0 else -1
            world=t[:3,:3].T@n;d-=n@t[:3,3];norm=np.linalg.norm(world)
            rows.append(world*sign/norm);limits.append(d*sign/norm)
    if rows:
        for i in range(3):
            for sign in (1,-1):
                r=linprog(np.eye(3)[i]*sign,A_ub=rows,b_ub=limits,bounds=list(zip(box[0],box[1])),method='highs')
                if r.status==2:return None
                if r.success:box[0 if sign==1 else 1,i]=r.x[i]
    return box

def audit(model,instance,depth=18):
    # A union can hide otherwise useful plane constraints. Prove each branch separately.
    for level,(region,t) in enumerate(instance.levels):
        if region.tree[0]=='or':
            import copy
            from dataclasses import replace
            branches=[]
            def collect(node):
                if node[0]=='or':collect(node[1]);collect(node[2])
                else:branches.append(node)
            collect(region.tree)
            if len(branches)<=16:
                results=[]
                for node in branches:
                    branch=copy.copy(region);branch.tree=node
                    levels=list(instance.levels);levels[level]=(branch,t)
                    results.append(audit(model,replace(instance,levels=levels),depth))
                if all(r['status'].startswith('proven_empty') for r in results):return {'status':'proven_empty_branches','branches':results}
                witness=next((r for r in results if r['status']=='nonempty_witness'),None)
                if witness:return witness
                return {'status':'unresolved','branches':results,'box':instance.box.tolist()}
    for region,_ in instance.levels:
        mandatory=guaranteed(region.tree)
        if any(-s in mandatory for s in mandatory):return {'status':'proven_empty_opposite_halfspaces'}
        for token in mandatory:
            if token<=0:continue
            outer=model.surfaces[token]
            for other in mandatory:
                if other>=0:continue
                inner=model.surfaces[-other]
                if outer.kind!=inner.kind:continue
                a,b=outer.coeffs,inner.coeffs
                contained=False
                if outer.kind.endswith('torus') and a[:4]==b[:4]:contained=a[4]>=b[4] and a[5]>=b[5]
                elif outer.kind=='sphere' and a[:3]==b[:3]:contained=a[3]>=b[3]
                elif outer.kind.endswith('cylinder') and a[:2]==b[:2]:contained=a[2]>=b[2]
                if contained:return {'status':'proven_empty_nested_surfaces','outside_surface':token,'inside_surface':-other}
    box=joint_box(model,instance)
    if box is None:return {'status':'proven_empty_linear'}
    if np.any(box[1]-box[0]<1e-9):return {'status':'degenerate_bound','box':box.tolist()}
    relational=relational_quadric_proof(model,instance,box)
    if relational:return relational
    boxes=box[None,...]
    for d in range(depth+1):
        lower,upper=level_interval(model,instance.levels,boxes[:,0],boxes[:,1],(-1,0,0))
        boxes=boxes[lower<=1e-10]
        if not len(boxes):return {'status':'proven_empty_interval','depth':d}
        centers=boxes.mean(1)
        fields=evaluate_levels(model,instance.levels,centers)
        if np.any(fields< -1e-9):return {'status':'nonempty_witness','point':centers[np.argmin(fields)].tolist(),'box':box.tolist()}
        if d==depth:break
        if len(boxes)>100000:break
        axis=np.argmax(boxes[:,1]-boxes[:,0],axis=1);mid=boxes.mean(1)
        a=boxes.copy();b=boxes.copy();indices=np.arange(len(boxes))
        a[indices,1,axis]=mid[indices,axis];b[indices,0,axis]=mid[indices,axis]
        boxes=np.concatenate([a,b])
    return {'status':'unresolved','remaining_boxes':len(boxes),'box':box.tolist()}

if __name__=='__main__':
    import sys,json,time,collections
    from pathlib import Path
    from core import Geometry
    from scene import instances
    folder=Path(sys.argv[1]);report=json.loads((folder/'report.json').read_text(encoding='utf-8'))
    m=Geometry.read(report['source']);leaves,_=instances(m);lookup={i.path:i for i in leaves}
    results=[];start=time.time()
    for index,item in enumerate(report['empty_mesh_instances']):
        result=audit(m,lookup[tuple(item['path'])]);results.append({**item,**result})
        if index%40==0:print(index+1,collections.Counter(x['status'] for x in results),'seconds',time.time()-start,flush=True)
    (folder/'empty_audit.json').write_text(json.dumps(results,ensure_ascii=False,indent=2),encoding='utf-8')
    print('COMPLETE',collections.Counter(x['status'] for x in results),flush=True)
