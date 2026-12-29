import json,sys,wave,pathlib
import numpy as np, torch
from nam.models import init_from_nam
model_path,out=pathlib.Path(sys.argv[1]),pathlib.Path(sys.argv[2])
R=48000; rng=np.random.default_rng(100)
def pluck(f,n,amp):  # Karplus-Strong string, original synthetic signal
    d=int(R/f); buf=rng.uniform(-1,1,d); buf-=buf.mean(); y=np.empty(n)
    for i in range(n):
        y[i]=buf[i%d]; buf[i%d]=0.498*(buf[i%d]+buf[(i+1)%d])
    return amp*y/np.abs(y).max()
x=np.zeros(3*R)
for t,f,a in [(0,82.41,.35),(.5,110,.25),(1.0,82.41,.4),(1.0,123.47,.3),(1.5,164.81,.1),(2.0,329.63,.3),(2.5,98,.4)]:
    s=int(t*R); x[s:]+=pluck(f,len(x)-s,a)
x*=0.5/np.abs(x).max()
def save(name,y):
    q=np.clip(np.round(np.asarray(y,dtype=np.float64)*8388608),-8388608,8388607).astype("<i4")
    with wave.open(str(out/name),"wb") as w:
        w.setnchannels(1);w.setsampwidth(3);w.setframerate(R)
        w.writeframes(q.view(np.uint8).reshape(-1,4)[:,:3].tobytes())
    return q/8388608
x=save("dry.wav",x)
subs=sorted(json.loads(model_path.read_text())["config"]["submodels"],key=lambda s:s["max_value"])
for s,name in ((subs[0],"light"),(subs[-1],"full")):
    m=init_from_nam(s["model"]).eval()
    with torch.no_grad(): y=m(torch.tensor(x,dtype=torch.float32),pad_start=True).numpy().reshape(-1)
    print(name,y.shape,"peak",np.abs(y).max(),"rms",np.sqrt((y**2).mean()),"receptive",m.receptive_field)
    save(f"reference-{name}.wav",y)
