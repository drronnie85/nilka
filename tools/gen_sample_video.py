# Приклад відео sdcard/media/"Nilka - Ringed planet.mjpeg": планета з кільцями, 240 кадрів 360x360 по колу (CC0).
# Сирі кадри RGB у stdout:
#   python tools/gen_sample_video.py | ffmpeg -f rawvideo -pix_fmt rgb24 -s 360x360 -r 24 -i - -pix_fmt yuvj420p -q:v 5 -f mjpeg OUT.mjpeg
import numpy as np, sys
N=360; F=240; SS=2; M=N*SS
rng=np.random.default_rng(7)
y,x=np.mgrid[0:M,0:M].astype(np.float32); x=(x-M/2)/(M/2); y=(y-M/2)/(M/2)
R=.43; tilt=.38; roll=np.deg2rad(-20)
c,s=np.cos(roll),np.sin(roll); X=x*c-y*s; Y=x*s+y*c
def smooth(a,b,v): t=np.clip((v-a)/(b-a),0,1); return t*t*(3-2*t)
r2=X*X+Y*Y; disc=r2<R*R; Z=np.sqrt(np.maximum(R*R-r2,0))/R
nx,ny=X/R,Y/R
ct,st=np.cos(tilt),np.sin(tilt)
lat=ny*ct+Z*st*-1; dep=ny*st+Z*ct   # tilt towards the viewer
lon=np.arctan2(nx,dep); lat=np.arcsin(np.clip(lat,-1,1))
L=np.array([-.62,-.45,.64]); L/=np.linalg.norm(L)
lx,ly=L[0]*c-L[1]*s,L[0]*s+L[1]*c
light=np.clip(nx*lx+ny*ly+Z*L[2],0,1)
edge=np.clip((R-np.sqrt(r2))*M/2+.5,0,1)
ry=Y/st; rr=np.hypot(X,ry); front=Y>0
def ring(r):
    d=smooth(.56,.585,r)*(1-smooth(.93,.95,r))*(1-.93*np.exp(-((r-.775)/.012)**2))
    d*=.62+.22*np.sin(r*95)+.16*np.sin(r*231+1); return np.clip(d,0,1)
ra=ring(rr)*.92
# planet's shadow on the ring: away from the light
sx,sy=-lx,-(ly*st+L[2]*ct); sl=np.hypot(sx,sy); sx/=sl; sy/=sl
along=X*sx+ry*sy; across=np.abs(X*-sy+ry*sx)
shadow=smooth(R*.96,R*1.04,across)+(along<0); shadow=np.clip(shadow,.12,1)
rc=np.stack([.93-.15*(rr-.56),.82-.12*(rr-.56),.66+.1*(rr-.56)],-1)*(shadow*ra)[...,None]
bands=np.array([[.80,.55,.36],[.95,.80,.60],[.70,.42,.30],[.98,.88,.72],[.83,.62,.45],[.60,.38,.32]])
waves=[(int(k),a,p,f) for k,a,p,f in zip(rng.integers(2,13,14),rng.uniform(.02,.07,14),rng.uniform(0,6.28,14),rng.uniform(4,22,14))]
stars=[(rng.integers(2,N-2),rng.integers(2,N-2),rng.uniform(.25,1),rng.uniform(0,6.28),rng.integers(1,5),rng.uniform(-.15,.15)) for _ in range(170)]
def down(a): return a.reshape(N,SS,N,SS,-1).mean((1,3))
neb=np.zeros((N,N,3),np.float32); gy,gx=np.mgrid[0:N,0:N]/N
for col,px,py,w in (((.10,.03,.16),.2,.75,.35),((.02,.07,.15),.8,.2,.4),((.08,.02,.07),.75,.85,.25)):
    neb+=np.array(col)*np.exp(-((gx-px)**2+(gy-py)**2)/w**2)[...,None]
alphaP=down((disc*edge)[...,None]); ringA=down(np.where(front|~disc,ra,0)[...,None])
ringC=down(np.where((front|~disc)[...,None],rc,0))
rim=np.exp(-((np.sqrt(r2)-R)/.035)**2)*(~disc)*np.clip(.35+.9*(X*lx+Y*ly)/R,0,1); glow=down(rim[...,None])*np.array([.35,.22,.16])
for f in range(F):
    t=2*np.pi*f/F; a=lon+t
    v=lat*1.0
    for k,amp,p,fr in waves: v=v+amp*.35*np.sin(k*a+p+fr*lat)
    q=(np.sin(v*9)+.5*np.sin(v*23+1)+1.5)/3*(len(bands)-1.001); q=np.clip(q,0,len(bands)-1.001); i=q.astype(int); w=(q-i)[...,None]
    col=bands[i]*(1-w)+bands[i+1]*w
    d=((np.angle(np.exp(1j*(a-1.2))))/.30)**2+((lat-.33)/.13)**2
    e=np.exp(-d*1.4)[...,None]; col=col*(1-e)+np.array([.78,.25,.16])*e
    col=col*(.04+1.08*light)[...,None]
    img=neb.copy()
    for sx_,sy_,b,p,k,h in stars:
        z=b*(.65+.35*np.sin(k*t+p)); cc=np.array([1+h,1,1-h])*z
        img[sy_,sx_]+=cc
        if b>.8:
            for ox,oy in((1,0),(-1,0),(0,1),(0,-1)): img[sy_+oy,sx_+ox]+=cc*.3
    planet=down(col*(disc*edge)[...,None])
    img=img*(1-alphaP)+planet+glow
    img=img*(1-ringA)+ringC
    sys.stdout.buffer.write((np.clip(img,0,1)**(1/1.15)*255+.5).astype(np.uint8).tobytes())
