# Ronin @tool 28/12/2026 DX12: compiles ../Present12.hlsl, Copy12.hlsl and Fixed12.hlsl into Backend/R3DPresent12.h, R3DCopy12.h and R3DFixed12.h
#   py -I shader_headers12.py [repo]
import re,subprocess,os,sys,tempfile
from concurrent.futures import ThreadPoolExecutor
def fxc():	# the newest one of the Windows SDK
    kits=os.path.join(os.environ.get("ProgramFiles(x86)","C:/Program Files (x86)"),"Windows Kits/10/bin")
    found=[os.path.join(kits,v,"x64/fxc.exe") for v in os.listdir(kits) if os.path.exists(os.path.join(kits,v,"x64/fxc.exe"))]
    if not found: raise SystemExit("no fxc.exe under "+kits)
    return max(found,key=lambda p:[int(n) for n in re.findall(r"\d+",os.path.basename(os.path.dirname(os.path.dirname(p))))])
FXC=fxc()
R=(sys.argv[1] if len(sys.argv)>1 else os.path.join(os.path.dirname(os.path.abspath(__file__)),"../../../../../../../..")).replace("\\","/").rstrip("/")+"/"
S=R+"GeneralsMD/Code/Libraries/Source/WWVegas/WW3D2/shaders"; B=R+"Core/Libraries/Source/WWVegas/WW3D2/Backend/"
SETS={"Present":[("vs","vs",{}),("ps","ps",{})],"Copy":[("vs","vs",{}),("ps","ps",{})],
 "Fixed":[("vs","vs",{}),("vs_clip","vs",{"CLIP":1})]+[("ps_%d%s"%(n,"_test" if t else ""),"ps",dict({"STAGES":n},**({"TEST":1} if t else {}))) for n in (1,2,4) for t in (0,1)]
  +[("game_%d%s"%(n,"_test" if t else ""),"ps",dict({"GAME":n},**({"TEST":1} if t else {}))) for n in (2,3,7,15,19,23,31) for t in (0,1)]}
def one(a):
    f,name,stage,d=a; out=os.path.join(tempfile.gettempdir(),"%s12_%s.dxbc"%(f,name))
    r=subprocess.run([FXC,"/nologo","/O3","/Qstrip_debug","/Qstrip_reflect","/T",stage+"_5_0","/E",stage+"_main"]+["/D%s=%s"%k for k in d.items()]+["/Fo",out,f+"12.hlsl"],cwd=S,capture_output=True,text=True)
    if r.returncode: raise SystemExit(f+" "+name+": "+r.stdout+r.stderr)
    return f,name,d,open(out,"rb").read()
jobs=[(f,n,s,d) for f,v in SETS.items() for n,s,d in v]
with ThreadPoolExecutor(8) as e: done=list(e.map(one,jobs))
for f in SETS:
    o=["// Made by shaders/tools/shader_headers12.py from shaders/%s12.hlsl."%f,""]
    for g,n,d,b in done:
        if g!=f: continue
        if d: o.append("// "+", ".join("%s=%s"%k for k in d.items()))
        o.append("static const unsigned char R3D%s12_%s[%d] ="%(f,n,len(b))); o.append("{")
        for i in range(0,len(b),32): o.append("\t"+",".join(map(str,b[i:i+32]))+",")
        o.append("};")
    t="\r\n".join(o)+"\r\n"; p=B+"R3D%s12.h"%f
    if not os.path.exists(p) or open(p,newline="",encoding="utf-8").read()!=t: open(p,"w",encoding="utf-8",newline="").write(t)
    print(f,len(t)//1024,"KB")
