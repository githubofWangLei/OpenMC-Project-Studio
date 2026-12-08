"""Developer utility: deterministic starter catalogs, not evaluated engineering specifications."""
import json
from pathlib import Path
root=Path(__file__).resolve().parents[1]/'data';root.mkdir(exist_ok=True)
def material(name,density,composition,description,basis='ao',sab=()):
 return dict(name=name,density=density,densityUnits='g/cm3',fractionType=basis,description=description,
             nuclides=[dict(type='element' if n.startswith('@') else 'nuclide',name=n.lstrip('@'),fraction=f) for n,f in composition],sab=list(sab))
mats=[
 material('轻水 Water',.997,[('H1',2),('O16',1)],'约293 K的入门模板；可按温度调整密度，使用c_H_in_H2O热散射数据。',sab=['c_H_in_H2O']),
 material('轻水 Water（无SAB测试模板）',1,[('H1',2),('O16',1)],'用于软件链路测试，未启用束缚热散射；实际计算应选择合适SAB。'),
 material('铝 Aluminium',2.70,[('@Al',1)],'自然铝，室温参考密度。'),
 material('铁 Iron',7.874,[('@Fe',1)],'自然铁，室温参考密度。'),
 material('铜 Copper',8.96,[('@Cu',1)],'自然铜，室温参考密度。'),
 material('钨 Tungsten',19.25,[('@W',1)],'自然钨，室温参考密度。'),
 material('硅 Silicon',2.329,[('@Si',1)],'自然硅，室温参考密度。'),
 material('石墨 Graphite',1.70,[('@C',1)],'示例体密度随牌号变化；需自行核对石墨SAB名称与适用温度。'),
 material('聚乙烯 Polyethylene',.94,[('H1',2),('@C',1)],'CH2组成，示例密度；可按实际库补充c_H_in_CH2。'),
 material('不锈钢304（示例）',8.0,[('@Fe',.70),('@Cr',.19),('@Ni',.10),('@Mn',.01)],'质量份额示例，不代表采购牌号化验；使用前按实测成分修改。','wo'),
 material('硼化碳 B4C',2.52,[('@B',4),('@C',1)],'自然硼B4C组成；B-10富集度需按实际材料修改。'),
 material('氦气 Helium',.000166,[('@He',1)],'约1atm、293K的参考密度；按实际压力温度修改。')]
(root/'materials.json').write_text(json.dumps(mats,ensure_ascii=False,indent=2),encoding='utf-8')
mesh=dict(type='regular',dimension=[20,20,20],lower_left=[-20,-20,-20],upper_right=[20,20,20])
def tally(name,description,scores,filters=(),**kwargs):return dict(name=name,description=description,scores=scores,nuclides=['total'],filters=list(filters),**kwargs)
templates=[
 tally('规则网格通量','三维mesh通量；按源粒子归一；网格体积与源强需另行归一。',['flux'],[dict(type='mesh',mesh=mesh)]),
 tally('指定栅元通量','bins填写几何信息页中的栅元编号。',['flux'],[dict(type='cell',bins=[1])]),
 tally('指定材料反应率','按材料ID筛选区域，支持多材料。',['total','absorption'],[dict(type='material',bins=[1])]),
 tally('全局核素反应率','无空间filter；可修改nuclides。',['absorption','fission','nu-fission']),
 tally('栅元能谱','前碰撞能量群，单位eV。',['flux'],[dict(type='cell',bins=[1]),dict(type='energy',bins=[0,0.625,1e5,1e6,2e7])]),
 tally('网格核热','中子局部核热eV/source；耦合计算可改heating。',['heating-local'],[dict(type='mesh',mesh=mesh)]),
 tally('网格表面电流','每网格边界的partial current；不能与普通mesh过滤混用。',['current'],[dict(type='meshsurface',mesh=mesh)],estimator='analog'),
 tally('几何表面电流','bins为现有surface ID；CAD自动生成表面ID以导出报告为准。',['current'],[dict(type='surface',bins=[1])],estimator='analog'),
 tally('散射转移矩阵','能量入/出群，需analog估计。',['scatter'],[dict(type='energy',bins=[0,1e6,2e7]),dict(type='energyout',bins=[0,1e6,2e7])],estimator='analog'),
 tally('氚产生','MT=105的(n,t)率；需合适核素和截面数据。',['(n,t)']),
 tally('DPA损伤能','damage-energy eV/source；DPA还需原子数及位移阈能换算。',['damage-energy']),
 tally('裂变功率','recoverable/prompt能量依赖库中可选数据。',['kappa-fission','fission-q-recoverable','fission-q-prompt']),
 tally('延迟中子群','延迟群1..6。',['delayed-nu-fission'],[dict(type='delayedgroup',bins=[1,2,3,4,5,6])]),
 tally('光子脉冲高度','仅cell与energy过滤，使用光子源和所需光子数据。',['pulse-height'],[dict(type='cell',bins=[1]),dict(type='energy',bins=[0,1e5,1e6,2e7])],estimator='analog'),
 tally('反应MT自定义','以102为例，scores可填写其他ENDF MT数字。',['102']),
 tally('Legendre散射矩','多项式展开的阶数由order设置。',['scatter'],[dict(type='legendre',order=3)],estimator='analog'),
 tally('能量响应函数','任意分段响应；响应系数和单位由用户提供。',['flux'],[dict(type='energyfunction',energy=[0,1e6,2e7],y=[0,1,1])]),
 tally('圆柱网格通量','r/phi/z网格，phi单位rad。',['flux'],[dict(type='mesh',mesh=dict(type='cylindrical',r_grid=[0,5,10],phi_grid=[0,6.283185307179586],z_grid=[-10,0,10],origin=[0,0,0]))]),
 tally('球网格通量','r/theta/phi网格，角度单位rad。',['flux'],[dict(type='mesh',mesh=dict(type='spherical',r_grid=[0,5,10],theta_grid=[0,3.141592653589793],phi_grid=[0,6.283185307179586],origin=[0,0,0]))]),
 tally('非均匀直角网格','各方向网格边界可不同间距。',['flux'],[dict(type='mesh',mesh=dict(type='rectilinear',x_grid=[-10,0,10],y_grid=[-10,0,10],z_grid=[-10,0,10]))])]
(root/'tallies.json').write_text(json.dumps(templates,ensure_ascii=False,indent=2),encoding='utf-8')
scores={'flux':'通量轨迹长度','total':'总反应率','scatter':'散射率','absorption':'吸收率','fission':'裂变率','nu-fission':'中子总产生率','prompt-nu-fission':'瞬发中子产生率','delayed-nu-fission':'延迟中子产生率','nu-scatter':'散射中子产生率','current':'净/部分电流','events':'计分事件数','inverse-velocity':'通量加权逆速度','heating':'耦合核热','heating-local':'中子局部核热','kappa-fission':'裂变可回收能','fission-q-prompt':'瞬发裂变能','fission-q-recoverable':'可回收裂变能','decay-rate':'延迟中子加权衰变率','damage-energy':'损伤能','pulse-height':'光子脉冲高度','elastic':'弹性散射','(n,2n)':'二中子反应','(n,3n)':'三中子反应','(n,gamma)':'俘获','(n,p)':'质子发射','(n,d)':'氘发射','(n,t)':'氚发射','(n,3He)':'氦3发射','(n,a)':'α发射','H1-production':'H1产生','H2-production':'H2产生','H3-production':'H3产生','He3-production':'He3产生','He4-production':'He4产生','photon-total':'光子总反应','coherent-scatter':'相干散射','incoherent-scatter':'非相干散射','photoelectric':'光电吸收','pair-production':'电子对产生','pair-production-electron':'电子场电子对产生','pair-production-nuclear':'核场电子对产生','ifp-time-numerator':'IFP寿命分子','ifp-beta-numerator':'IFP延迟份额分子','ifp-denominator':'IFP分母'}
filters=['cell','cellfrom','cellborn','cellinstance','material','materialfrom','surface','universe','distribcell','mesh','meshsurface','meshborn','meshmaterial','energy','energyout','time','mu','musurface','polar','azimuthal','particle','collision','delayedgroup','energyfunction','legendre','spatiallegendre','sphericalharmonics','zernike','zernikeradial','weight','parentnuclide']
(root/'tally-capabilities.json').write_text(json.dumps(dict(target='OpenMC 0.15.3',sources=['https://docs.openmc.org/en/stable/usersguide/tallies.html','https://docs.openmc.org/en/stable/io_formats/tallies.html'],scores=scores,filters=filters,extensions=['任意正整数ENDF MT','photoelectric-<subshell>','非结构网格XML，依赖OpenMC构建支持','较新OpenMC的新增过滤器由实际运行环境验证']),ensure_ascii=False,indent=2),encoding='utf-8')
