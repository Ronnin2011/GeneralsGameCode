# Ronin @tool 28/12/2026 DX12: gives each compiled Direct3D 9 shader its Direct3D 12 twin. The twin (shader model 5, made from the same HLSL)
# goes into a comment block of the .vso/.pso, which Direct3D 9 skips; the shader's own Direct3D 9 code stays as it is.
#   py -I shader_twins.py [--root <repo>] [--out <folder>] [names...]
# Name.pso comes from ../Name_ps.hlsl, Name.vso from ../Name_vs.hlsl (SPECIAL has the exceptions). Without --out it writes into the repo's Shaders
# folder, without names it takes every .vso and .pso there. Run it after each fxc: a file without its twin draws nothing on Direct3D 12.
import re,os,sys,struct,subprocess,tempfile
from concurrent.futures import ThreadPoolExecutor
def fxc():	# the newest one of the Windows SDK
    kits=os.path.join(os.environ.get("ProgramFiles(x86)","C:/Program Files (x86)"),"Windows Kits/10/bin")
    found=[os.path.join(kits,v,"x64/fxc.exe") for v in os.listdir(kits) if os.path.exists(os.path.join(kits,v,"x64/fxc.exe"))]
    if not found: raise SystemExit("no fxc.exe under "+kits)
    return max(found,key=lambda p:[int(n) for n in re.findall(r"\d+",os.path.basename(os.path.dirname(os.path.dirname(p))))])
FXC=fxc()
def option(name,default):
    if name not in sys.argv: return default
    i=sys.argv.index(name); v=sys.argv[i+1]; del sys.argv[i:i+2]; return v.replace("\\","/").rstrip("/")+"/"
ROOT=option("--root",os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)),"../../../../../../../..")).replace("\\","/")+"/")
SRC=ROOT+"GeneralsMD/Code/Libraries/Source/WWVegas/WW3D2/shaders/"
IN=ROOT+"GeneralsMD/Code/GameEngineDevice/Source/W3DDevice/GameClient/Shaders/"
OUT=option("--out",IN)
TMP=tempfile.gettempdir().replace("\\","/")+"/shader_twins/"
SPECIAL={"RigidInstance.vso":("RigidInstance.hlsl",[]),"RigidInstance_NoColor.vso":("RigidInstance_NoColor.hlsl",[]),"distortion.pso":("distortion.hlsl",[]),"distortion_vs.vso":("distortion_vs.hlsl",[]),
 "terrainpermaterial_vs.vso":("terrainpermaterial_vs.hlsl",[]),"terrainpermaterial.pso":("terrainpermaterial_ps.hlsl",[]),"RigidInstanceCutout.pso":("RigidInstance_ps.hlsl",["CUTOUT=1"]),
 "ReflectiveRigidBody.pso":("ReflectiveRigid_ps.hlsl",["REFLECTIVE_BODY=1"]),"WaterFlatRiver.pso":("WaterFlat_ps.hlsl",["FLAT_RIVER=1"]),"WaterSeaRiver.pso":("WaterSea_ps.hlsl",["WATER_RIVER=1"]),
 "WaterSeaViews.pso":("WaterSea_ps.hlsl",["WATER_VIEWS=1"]),"WaterSeaRiverViews.pso":("WaterSea_ps.hlsl",["WATER_RIVER=1","WATER_VIEWS=1"])}
def run(args,cwd=SRC):
    return subprocess.run([FXC,"/nologo"]+args,cwd=cwd,capture_output=True,text=True)
# ---- the Direct3D 9 file
def comments(b):
    p=4
    while p+4<=len(b):
        t=struct.unpack_from("<I",b,p)[0]
        if t&0xffff!=0xfffe: return
        n=((t>>16)&0x7fff)*4; yield p,b[p+4:p+4+n]; p+=4+n
def ctab(b):
    out={}
    for p,c in comments(b):
        if c[:4]!=b"CTAB": continue
        t=c[4:]; n,info=struct.unpack_from("<II",t,12)
        s=lambda o:t[o:t.index(b"\0",o)].decode()
        for i in range(n):
            name,rs,ri,rc,_,ti,_=struct.unpack_from("<IHHHHII",t,info+i*20); out[s(name)]=(rs,ri,rc)
    return out
# ---- HLSL
PRELUDE='''
float4 r3dTex2D(Texture2D t, SamplerState s, float2 c) { return t.Sample(s, c); }
float4 r3dTex2D(Texture2D t, SamplerState s, float2 c, float2 x, float2 y) { return t.SampleGrad(s, c, x, y); }
float4 r3dTex2Dlod(Texture2D t, SamplerState s, float4 c) { return t.SampleLevel(s, c.xy, c.w); }
float4 r3dTex2Dbias(Texture2D t, SamplerState s, float4 c) { return t.SampleBias(s, c.xy, c.w); }
float4 r3dTex2Dgrad(Texture2D t, SamplerState s, float2 c, float2 x, float2 y) { return t.SampleGrad(s, c, x, y); }
float4 r3dTex2Dproj(Texture2D t, SamplerComparisonState s, float4 c) { return t.SampleCmpLevelZero(s, c.xy / c.w, c.z / c.w).xxxx; }
float4 r3dTexCUBE(TextureCube t, SamplerState s, float3 c) { return t.Sample(s, c); }
float4 r3dTexCUBElod(TextureCube t, SamplerState s, float4 c) { return t.SampleLevel(s, c.xyz, c.w); }
'''
for n,t in enumerate(("float","float2","float3","float4")):
    PRELUDE+="%s r3dPow(%s a, %s b) { return pow(max(abs(a), 1e-30), b); }\n"%(t,t,t)
    PRELUDE+="%s r3dSqrt(%s a) { return sqrt(abs(a)); }\n%s r3dRsqrt(%s a) { return rsqrt(max(abs(a), 1e-37)); }\n%s r3dLog2(%s a) { return log2(max(abs(a), 1e-37)); }\n%s r3dLog(%s a) { return log(max(abs(a), 1e-37)); }\n"%((t,)*8)
    if n: PRELUDE+="%s r3dNormalize(%s a) { return a * rsqrt(max(dot(a, a), 1e-37)); }\n"%(t,t)
RENAME={"tex2D":"r3dTex2D","tex2Dlod":"r3dTex2Dlod","tex2Dbias":"r3dTex2Dbias","tex2Dgrad":"r3dTex2Dgrad","tex2Dproj":"r3dTex2Dproj","texCUBE":"r3dTexCUBE","texCUBElod":"r3dTexCUBElod",
 "pow":"r3dPow","sqrt":"r3dSqrt","rsqrt":"r3dRsqrt","log2":"r3dLog2","log":"r3dLog","normalize":"r3dNormalize"}
def width(t):
    m=re.fullmatch(r"(?:float|half|int|uint)([1-4]?)",t)
    if not m: raise ValueError("type "+t)
    return int(m[1] or 1)
def split(s):
    out=[];d=0;c=""
    for ch in s:
        if ch in "([<{": d+=1
        if ch in ")]>}": d-=1
        if ch=="," and d==0: out.append(c); c=""
        else: c+=ch
    return [x.strip() for x in out+[c] if x.strip()]
def sem(s):
    m=re.fullmatch(r"([A-Za-z_]+?)(\d*)",s.strip()); return m[1].upper(),int(m[2] or 0)
def convert(text,ct,vertex):
    text=re.sub(r"(?m)^\s*#line.*$|//[^\n]*","",text.replace("\0",""))
    text=re.sub(r" \. ",".",text)
    text=re.sub(r"/\*.*?\*/","",text,flags=re.S)
    # samplers: a name becomes two
    sam={}
    def decl(m):
        kind,name,reg=m[1],m[2],m[3]
        r=int(reg) if reg else ct[name][1] if name in ct else None
        if r is None: return ""		# not used by the shader
        sam[name]=(kind,r); return "\0S%s\0"%name
    text=re.sub(r"\b(?:uniform\s+)?(sampler|sampler2D|samplerCUBE)\s+(\w+)\s*(?::\s*register\s*\(\s*s(\d+)\s*\))?\s*;",decl,text)
    params={}		# function -> [(place, name)]
    for m in re.finditer(r"\b\w+\s+(\w+)\s*\(([^()]*\bsampler(?:2D|CUBE)?\s+\w+[^()]*)\)",text):
        params[m[1]]=[(i,re.fullmatch(r"(sampler\w*)\s+(\w+)",p)) for i,p in enumerate(split(m[2])) if re.fullmatch(r"sampler\w*\s+\w+",p)]
    names=set(sam)|{q[2] for v in params.values() for _,q in v}
    # which of them are read with a comparison: tex2Dproj, straight or through a function's parameter
    shadow=set(re.findall(r"\btex2Dproj\s*\(\s*(\w+)",text))
    for _ in range(4):
        for f,v in params.items():
            for i,q in v:
                if q[2] not in shadow: continue
                for m in re.finditer(r"\b%s\s*\("%f,text):
                    d=1;e=m.end()
                    while d: d+=(text[e]=="(")-(text[e]==")"); e+=1
                    a=split(text[m.end():e-1])
                    if i<len(a) and a[i] in names: shadow.add(a[i])
    kinds={}
    def param(m):
        kinds[m[2]]=m[1]; return "\1%s %s"%("C" if m[1]=="samplerCUBE" else "T",m[2])
    text=re.sub(r"\b(sampler2D|samplerCUBE|sampler)\s+(\w+)",param,text)
    if names: text=re.sub(r"(?<!\x01T )(?<!\x01C )(?<!\0S)(?<!\.)\b(%s)\b"%"|".join(names),lambda m:"%s_t, %s_s"%(m[1],m[1]),text)
    st=lambda n:"SamplerComparisonState" if n in shadow else "SamplerState"
    text=re.sub("\1([TC]) (\\w+)",lambda m:"%s %s_t, %s %s_s"%("TextureCube" if m[1]=="C" else "Texture2D",m[2],st(m[2]),m[2]),text)
    text=re.sub("\0S(\\w+)\0",lambda m:"%s %s_t : register(t%d); %s %s_s : register(s%d);"%("TextureCube" if sam[m[1]][0]=="samplerCUBE" else "Texture2D",m[1],sam[m[1]][1],st(m[1]),m[1],sam[m[1]][1]),text)
    text=re.sub(r"(?<!\.)\b(%s)\s*\("%"|".join(RENAME),lambda m:RENAME[m[1]]+"(",text)
    # main
    structs={}
    for m in re.finditer(r"\bstruct\s+(\w+)\s*\{([^{}]*)\}\s*;",text):
        f=[]
        for x in m[2].split(";"):
            if not x.strip(): continue
            q=re.fullmatch(r"\s*(?:centroid\s+)?(\w+)\s+(\w+)\s*(?:\[\s*(\d+)\s*\])?\s*:\s*(\w+)\s*",x)
            if not q: f=None; break
            f.append((q[1],q[2],int(q[3] or 0),sem(q[4])))
        structs[m[1]]=f
    m=re.search(r"\b(\w+)\s+main\s*\(([^()]*)\)\s*(?::\s*(\w+))?\s*\{",text)
    if not m: raise ValueError("no main")
    ret,args,rsem=m[1],split(m[2]),m[3]
    text=text[:m.start()]+re.sub(r"\bmain\b","r3dMain",m[0],count=1)+text[m.end():]
    call=[];before=[];after=[];wparams=[]
    # what the shader hands on: (expression, type, semantic)
    given=[]
    def fields(t,n):
        if t in structs:
            for ft,fn,dim,(sn,si) in structs[t]:
                for k in range(max(dim,1)): yield "%s.%s%s"%(n,fn,"[%d]"%k if dim else ""),ft,(sn,si+k)
    for k,a in enumerate(args):
        q=re.fullmatch(r"(?:(in|out|inout)\s+)?(?:centroid\s+)?(\w+)\s+(\w+)\s*(?::\s*(\w+))?",a)
        if not q: raise ValueError("parameter "+a)
        way,t,n,s=q[1] or "in",q[2],"a%d"%k,q[4]
        call.append(n)
        if way=="out":
            before.append("%s %s;"%(t,n)); given+=list(fields(t,n)) if t in structs else [(n,t,sem(s))]
        elif vertex: wparams.append("%s %s%s"%(t,n," : "+s if s else ""))
        else:
            before.append("%s %s = (%s)0;"%(t,n,t))
            for e,ft,(sn,si) in (list(fields(t,n)) if t in structs else [(n,t,sem(s))]):
                w="xyzw"[:width(ft)]
                src={"POSITION":"floor(i.position)","VPOS":"floor(i.position)","SV_POSITION":"i.position","COLOR":"i.color%d"%si,"TEXCOORD":"i.uv%d"%si,"FOG":"i.fog"}.get(sn)
                if sn=="VFACE": before.append("%s = front ? 1.0 : -1.0;"%e); wparams.append("bool front : SV_IsFrontFace"); continue
                if not src or (sn=="TEXCOORD" and si>9): raise ValueError("input %s%d"%(sn,si))
                before.append("%s = %s.%s;"%(e,src,w))
    if ret!="void":
        before.append("%s r = r3dMain(%s);"%(ret,", ".join(call))); given+=list(fields(ret,"r")) if ret in structs else [("r",ret,sem(rsem))]
    else: before.append("r3dMain(%s);"%", ".join(call))
    targets=[]
    for e,t,(sn,si) in given:
        w=width(t); sw="xyzw"[:w]
        if vertex:
            to={"POSITION":"o.position","COLOR":"o.color%d"%si,"TEXCOORD":"o.uv%d"%si,"FOG":"o.fog"}.get(sn)
            if not to or (sn=="TEXCOORD" and si>9): raise ValueError("output %s%d"%(sn,si))
            after.append("%s.%s = %s;"%(to,sw,e))
        elif sn in("COLOR","SV_TARGET"): targets.append(si); after.append("t%d = %s;"%(si,e)); wparams.append("out float4 t%d : SV_Target%d"%(si,si))
        elif sn=="DEPTH": after.append("depth = %s;"%e); wparams.append("out float depth : SV_Depth")
        else: raise ValueError("output "+sn)
    if vertex: wparams.append("out Between12 o"); before.insert(0,"o = (Between12)0;")
    else:
        wparams.insert(0,"Between12 i")
    body="void r3dMain12(%s)\n{\n\t%s\n}\n"%(", ".join(wparams),"\n\t".join(before+after+([] if vertex else ["ALPHA_TEST(t0.a)"])))
    head=open(SRC+"Root12.hlsli").read()
    test="" if vertex else "#ifdef TEST\n#define ALPHA_TEST(a) if (alphaFails12(a)) { discard; }\n#else\n#define ALPHA_TEST(a)\n#endif\n"
    mask=0;cmp=0
    for n,(k,r) in sam.items(): mask|=1<<r; cmp|=(1<<r) if n in shadow else 0
    return head+PRELUDE+test+text+"\n"+body,mask,cmp
def one(name):
    vertex=name.endswith(".vso"); base=name[:-4]
    src,defs=SPECIAL.get(name,(base+("_vs" if vertex else "_ps")+".hlsl",[]))
    if not os.path.exists(os.path.join(SRC,src)): return name,"no source "+src
    b=open(IN+name,"rb").read(); ct=ctab(b); os.makedirs(TMP,exist_ok=True); t=TMP+name
    r=run(["/P",t+".i"]+[x for d in defs for x in("/D",d)]+[src])
    if r.returncode: return name,"preprocess: "+r.stdout+r.stderr
    try: text,mask,cmp=convert(open(t+".i",encoding="utf-8",errors="replace").read(),ct,vertex)
    except ValueError as e: return name,"convert: %s"%e
    open(t+".hlsl","w",encoding="utf-8").write(text)
    blobs=[]
    for d in ([] ,) if vertex else ([],["/D","TEST=1"]):
        o=t+(".t" if d else ".p")+".dxbc"
        r=run(["/T",("vs" if vertex else "ps")+"_5_0","/E","r3dMain12","/O3","/I",SRC,"/Fo",o,"/Fc",o+".txt"]+d+[t+".hlsl"])
        if r.returncode: return name,"\n   ".join(["compile:"]+[l for l in (r.stdout+r.stderr).splitlines() if "error" in l][:4])
        code=o+".s"; run(["/dumpbin","/Qstrip_debug","/Qstrip_reflect","/Fo",code,o]); blobs.append(open(code,"rb").read())
        if not d: asm=open(o+".txt").read(); warn=[l for l in (r.stdout+r.stderr).splitlines() if "warning" in l]
    n=re.search(r"dcl_constantbuffer CB0\[(\d+)\]",asm); consts=int(n[1]) if n else 0
    # every constant and texture must sit where Direct3D 9 has it
    bad=[]
    for m in re.finditer(r"//\s+(?:row_major |column_major )?\w+ (\w+)(?:\[\d+\])?;\s*// Offset:\s*(\d+) Size:\s*(\d+)( \[unused\])?",asm):
        if m[4] or m[1].startswith("g_AlphaTest") or m[1].startswith("g_Clip"): continue
        if m[1] not in ct: bad.append("%s is not in the Direct3D 9 table"%m[1])
        elif ct[m[1]][1]*16!=int(m[2]): bad.append("%s at c%g, Direct3D 9: c%d"%(m[1],int(m[2])/16,ct[m[1]][1]))
    used=0
    for m in re.finditer(r"dcl_resource_texture\w+ \([^)]*\) t(\d+)",asm): used|=1<<int(m[1])
    cubes=0
    for q in re.finditer(r"dcl_resource_texturecube \([^)]*\) t(\d+)",asm): cubes|=1<<int(q[1])
    outputs=0
    for q in re.finditer(r"dcl_output o(\d+)\.",asm): outputs|=1<<int(q[1])
    head=struct.pack("<8I",1,consts,used,cmp&used,cubes,0 if vertex else outputs,len(blobs[0]),len(blobs[1]) if len(blobs)>1 else 0)
    pad=lambda x:x+b"\0"*(-len(x)%4)
    c=head+pad(blobs[0])+(pad(blobs[1]) if len(blobs)>1 else b"")
    p=4
    out=b[:4]
    for q,x in comments(b):
        if x[:4]!=b"DX12": out+=b[q:q+4+len(x)]
        p=q+4+len(x)
    most=0x7ff0*4
    for q in range(0,len(c),most):
        x=b"DX12"+c[q:q+most]; out+=struct.pack("<I",0xfffe|(len(x)//4)<<16)+x
    out+=b[p:]
    os.makedirs(OUT,exist_ok=True); open(OUT+name,"wb").write(out)
    return name,("BAD " if bad else "ok ")+"%d constants, textures %x, compared %x, cubes %x, targets %x, %d + %d bytes; file %d -> %d %s %s"%(consts,used,cmp&used,cubes,0 if vertex else outputs,len(blobs[0]),len(blobs[1]) if len(blobs)>1 else 0,len(b),len(out),"; ".join(bad),"; ".join(sorted({re.search(r"warning (X\d+)",w)[1] for w in warn if re.search(r"warning (X\d+)",w)})))
if __name__=="__main__":
    names=sys.argv[1:] or sorted(f for f in os.listdir(IN) if f.endswith((".pso",".vso")))
    with ThreadPoolExecutor(8) as e:
        res=list(e.map(one,names))
    for n,r in res: print("%-28s %s"%(n,r))
    good=sum(r.startswith("ok") for _,r in res); print(good,"of",len(res)); sys.exit(good!=len(res))
