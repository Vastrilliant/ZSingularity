import sys
import glob,re,collections,json
import tree_sitter_c_sharp as cs
from tree_sitter import Language,Parser
P=Parser(Language(cs.language()))
DUMP,LETHE,MSS,MOTIONS,TEXT,IL2CPP,OUT=sys.argv[1:8]
roots={"Lethe":LETHE,"MSS":MSS,"motions":MOTIONS}
def walk(n):
    yield n
    for c in n.children: yield from walk(c)
def T(n): return n.text.decode('utf-8','replace')
def attrs(n):
    for c in n.children:
        if c.type=='attribute_list':
            for a in c.children:
                if a.type=='attribute' and T(a.child_by_field_name('name')).split('.')[-1] in('HarmonyPatch','HarmonyPatchAttribute'):
                    al=[x for x in a.children if x.type=='attribute_argument_list']
                    yield [T(x) for x in al[0].named_children] if al else []
def parse(args,d):
    for a in args:
        if a.startswith('new ') or a.startswith('(Type[])') or 'Type[]' in a:
            d['sig']=re.findall(r'typeof\(([^()]*(?:\([^()]*\))?)\)',a)
        elif a.startswith('typeof('): d['type']=a[7:-1]
        elif a.startswith('nameof('): d['name']=a[7:-1].split('.')[-1]
        elif a.startswith('"'): 
            v=a[1:-1]
            if ':' in v: d['type'],d['name']=v.split(':')
            else: d['name']=v
        elif 'MethodType' in a or a.startswith('(MethodType)'): d['kind']=a
        else: d.setdefault('other',[]).append(a)
out=[]
for mod,r in roots.items():
    for f in glob.glob(r+'/**/*.cs',recursive=True):
        root=P.parse(open(f,'rb').read()).root_node
        for n in walk(root):
            if n.type!='method_declaration': continue
            ma=list(attrs(n))
            if not ma: continue
            d={}
            cl=n.parent
            chain=[]
            while cl:
                if cl.type=='class_declaration': chain.append(cl)
                cl=cl.parent
            for c in reversed(chain[:1]):
                for a in attrs(c): parse(a,d)
            for a in ma: parse(a,d)
            d.update(mod=mod,file=f.split('/')[-1],patch=T(n.child_by_field_name('name')))
            out.append(d)
import json
import re,collections,glob
classes=[];cur=None;asm=None
for line in open(DUMP,errors='replace'):
    line=line.rstrip('\n')
    if line.startswith('// Assembly '): asm=line.split()[2]; continue
    if line and not line[0].isspace():
        m=re.match(r'^(?:[a-z]+ )*?(?:class|struct|interface|enum) (.+?)(?: : .*)?$',line)
        if m: cur={'name':m.group(1),'asm':asm,'m':[]}; classes.append(cur)
        continue
    m=re.match(r'^\t(.*?)\((.*)\)[^()]*; // [^\n]*?VA 0x([0-9a-f]+)( Module [0-9]+)? Size 0x([0-9a-f]+)',line)
    if m and cur:
        head=m.group(1); name=head.split()[-1]
        cur['m'].append((name,m.group(2),int(m.group(3),16),int(m.group(5),16),head,(m.group(4) or '').strip()))
def norm(t):
    t=re.sub(r'<[A-Za-z0-9_., ]*>$','',t.strip().rstrip('&?'))
    return t.replace('Il2CppSystem.','System.').replace('+','.')
def simple(t):
    t=norm(t); arr='[]' if t.endswith('[]') else ''; t=t.replace('[]','')
    s=t.split('<')[0].split('.')[-1]
    return {'Int32':'int','String':'string','Boolean':'bool','Single':'float','Int64':'long','Object':'object'}.get(s,s)+arr
idx=collections.defaultdict(list)
for c in classes: idx[re.sub(r'<.*>$','',c['name']).split('.')[-1]].append(c)
def params(p):
    out=[];d=0;cur=''
    for ch in p+',':
        if ch=='<':d+=1
        if ch=='>':d-=1
        if ch==',' and not d:
            if cur.strip():
                toks=cur.split('=')[0].strip().rsplit(' ',1)[0]
                out.append(simple(re.sub(r'^(ref|out|in|params) ','',toks)))
            cur=''
        else: cur+=ch
    return out
def find(tname,mname,sig=None,usings=(),declared_only=False):
    tname=norm(tname.replace('global::',''))
    cands=[c for c in idx.get(tname.split('.')[-1],[]) if c['name']==tname or c['name'].endswith('.'+tname)]
    withm=[c for c in cands if any(x[0].replace('<','_').replace('>','_')==mname.replace('<','_').replace('>','_') for x in c['m'])]
    if not withm: return None,('no class' if not cands else 'no method')
    if len(withm)>1:
        ex=[c for c in withm if c['name']==tname]
        us=[c for c in withm if c['name'].rsplit('.',1)[0] in usings]
        ac=[c for c in withm if c['asm']=='Assembly-CSharp.dll']
        for s in (us,ex,ac):
            if s: withm=s;break
    if len(withm)>1: return None,'ambiguous class '+','.join(c['name'] for c in withm)
    c=withm[0]; ms=[x for x in c['m'] if x[0].replace('<','_').replace('>','_')==mname.replace('<','_').replace('>','_')]
    if sig is not None:
        want=[simple(s.replace('MakeByRefType','')) for s in sig]
        ex=[x for x in ms if params(x[1])==want]
        if len(ex)!=1 and len(ms)==1 and len(params(ms[0][1]))==len(want) and mname=='UpdateData': ex=ms
        if len(ex)!=1: return None,'signature %s vs %s'%(want,[params(x[1]) for x in ms])
        ms=ex
    return [(c['name'],)+x for x in ms],None
files={f.split('/')[-1]:set(re.findall(r'^\s*using (?:Il2Cpp)?([\w.]+);',open(f,errors='replace').read(),re.M)) for f in [p for r in roots.values() for p in glob.glob(r+'/**/*.cs',recursive=True)]}
targets={};bad=[];modded=[]
def add(t,m,sig=None,src='',u=()):
    r,e=find(t,m,sig,u)
    if not r: bad.append((src,t,m,e)); return
    for cls,name,p,va,size,head,mod in r:
        if mod: modded.append((cls+'.'+name,va,mod,src))
        if mod: continue
        targets.setdefault(va,{'size':size,'names':set(),'src':set()})
        targets[va]['names'].add('%s.%s(%s)'%(cls,name,','.join(params(p)))); targets[va]['src'].add(src)
for x in out:
    if 'other' in x: continue
    add('System.Type' if x['type']=='Type' else x['type'],x['name'],x.get('sig'),x['mod'],files[x['file']])
add('UnityEngine.Networking.DownloadHandler','get_data',src='zsil')
add('Server.HttpApiRequester','AddRequest',src='Lethe')
add('UnityEngine.SystemInfo','get_deviceUniqueIdentifier',src='Lethe')
add('StoryDataParser','GetScriptText',src='Lethe');add('StoryDataParser','GetEffectText',src='Lethe')
add('UnityEngine.Rendering.Universal.ScriptableRenderPass','Execute',src='Lethe')
add('SDCharacterSkinUtil','CreateSkin',['BattleUnitView','string','Transform','DelegateEvent'],'Lethe')
add('SDCharacterSkinUtil','CreateSkin',['BattleUnitView','BattleUnitModel','Transform','DelegateEvent','Nullable<Vector3>'],'Lethe')
for t in ('ChangeStatIncludeMp','ChangeStatExceptMp','ChangeStatPart','ChangeStatPlayer'): add(t,'ChangeMp',src='MSS')
for c in classes:
    multi=[]
    if c['name'].split('.')[-1]=='TextAssetPatchInfoManager': multi=[x for x in c['m'] if x[0].startswith('Calculate')]
    if c['name']=='UnityEngine.PlayerPrefs': multi=[x for x in c['m'] if x[0].startswith('Set') and 'public' in x[4]]
    for x in multi:
        targets.setdefault(x[2],{'size':x[3],'names':set(),'src':set()});targets[x[2]]['names'].add(c['name']+'.'+x[0]);targets[x[2]]['src'].add('Lethe')

targets.setdefault(0x85b0ab8,{'size':0x88,'names':set(),'src':set()})
targets[0x85b0ab8]['names'].add('System.Type.GetType(string)')
bad=[b for b in bad if b[2]!='GetType']
targets.setdefault(0x2aef510,{'size':0x6a8,'names':set(),'src':set()})
targets[0x2aef510]['names'].add('LoginSceneManager.Start()')
il=open(IL2CPP,'rb').read();tx=open(TEXT,'rb').read()
IL_BASE,TEXT_BASE=0x1e6d928,0x4100
def word(va):
    b,o=(il,va-IL_BASE) if va>=IL_BASE else (tx,va-TEXT_BASE)
    return int.from_bytes(b[o:o+4],'little')
rows=[]
for va,v in sorted(targets.items()):
    words=[word(va+i*4) for i in range(min(6,v['size']//4))]
    patched=len(words)>2 and words[0]&0x9f00001f==0x90000010 and words[2]==0xd61f0200
    rows.append('  [%s, 0x%x, %d, "%s"],'%(json.dumps(sorted(v['names'])[0]),va,v['size'],'' if patched else ''.join('%08x'%w for w in words)))
open(OUT,'w').write('export const LETHE_SITES = [\n'+'\n'.join(rows)+'\n];\n')
print(len(rows),'sites')
for b in bad: print('unresolved',b[0],b[1]+'.'+b[2],b[3])
