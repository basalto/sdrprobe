import numpy as np,sys
f=sys.argv[1]; x=np.fromfile(f,dtype='<i2').astype(np.float32); 
print('peak count',np.abs(x).max(),'rms',x.std())
x=(x[0::2]+1j*x[1::2]).astype(np.complex64)
FS=15.36e6;N=1024;FR=153600;NRB=50
def gold(ci,n):
    L=1600+n+31;a=np.zeros(L,np.uint8);b=np.zeros(L,np.uint8);a[0]=1
    for i in range(31):b[i]=(ci>>i)&1
    for i in range(L-31):
        a[i+31]=a[i+3]^a[i];b[i+31]=b[i+3]^b[i+2]^b[i+1]^b[i]
    return (a^b)[1600:1600+n]
def pss(u):
    n=np.arange(62);d=np.where(n<31,np.exp(-1j*np.pi*u*n*(n+1)/63),np.exp(-1j*np.pi*u*(n+1)*(n+2)/63))
    X=np.zeros(N,complex);X[-31:]=d[:31];X[1:32]=d[31:];return np.fft.ifft(X)*N/np.sqrt(62)
def corr(seg,p):
    M=len(seg);return np.abs(np.fft.ifft(np.fft.fft(seg)*np.conj(np.fft.fft(p,M))))[:M-N]
best=max(((c:=corr(x[:FR//2+N],pss(u))).max(),c.argmax(),i) for i,u in enumerate((25,29,34)))
pk,t0,n2=best;print('n_id_2',n2,'at',t0)
p=pss((25,29,34)[n2]);H=FR//2
# continuity: PSS position in every half frame, free search
pos=[]
for k in range(1,(len(x)-FR)//H):
    s=t0+k*H-H//2
    if s<0: continue
    c=corr(x[s:s+H+N],p);pos.append(c.argmax()-H//2)
pos=np.array(pos);print('half frames',len(pos),'pss drift first/last',pos[:5],pos[-5:],'jumps>8:',(np.abs(np.diff(pos))>8).sum())
print('jump sizes',np.diff(pos)[np.abs(np.diff(pos))>8][:20])
PCI=int(sys.argv[2]);assert PCI%3==n2
def crs(ns,l,port):
    c=gold(2**10*(7*(ns+1)+l+1)*(2*PCI+1)+2*PCI+1,440).astype(float)
    r=((1-2*c[0::2])+1j*(1-2*c[1::2]))/np.sqrt(2)
    v={(0,0):0,(0,1):3,(4,0):3,(4,1):0}[(l,port)]
    m=np.arange(2*NRB);return 6*m+(v+PCI)%6,r[m+110-NRB]
def grid(st,l):
    # symbol l of slot starting st; back off 20 samples into the CP
    a=st+80+l*(N+72)+(0 if l==0 else 0)-20
    X=np.fft.fft(x[a:a+N]);g=np.concatenate([X[-300:],X[1:301]])
    k=np.concatenate([np.arange(-300,0),np.arange(1,301)]);return g*np.exp(2j*np.pi*k*20/N)
# slot 0 of the PSS subframe: PSS is last symbol (6) of slot 0/10
off=80+6*(N+72)
# cfo from CP
def cfo(st):
    s=0
    for l in range(7):
        a=st+80+l*(N+72);s+=np.vdot(x[a-60:a],x[a-60+N:a+N])
    return np.angle(s)/(2*np.pi)*15000
sl=[t0+k*H-off+pos[k-1] if k else t0-off for k in range(len(pos))]
sl=[s for s in sl if s>0]
print('cfo Hz',np.mean([cfo(s) for s in sl[:40]]))
def coh(st,ns,port=0):
    k,r=crs(ns,0,port);h=grid(st,0)[k]*np.conj(r);d=h[1:]*np.conj(h[:-1]);return abs(d.sum())/np.abs(d).sum()
half=0 if coh(sl[0],0)>coh(sl[0],10) else 1
print('coherence slot0/slot10',coh(sl[0],0),coh(sl[0],10))
snr=[];cf=[];code={1:[0,1,1],2:[1,0,1],3:[1,1,0]}
for j,s in enumerate(sl):
    ns=0 if (j+half)%2==0 else 10
    g=grid(s,0);hs=[]
    for port in(0,1):
        k,r=crs(ns,0,port);h=g[k]*np.conj(r);hs.append(np.interp(np.arange(600),k,h.real)+1j*np.interp(np.arange(600),k,h.imag))
        if port==0:
            e=h[1:-1]-(h[:-2]+h[2:])/2;snr.append((np.abs(h[1:-1])**2,np.abs(e)**2/1.5))
    kb=6*(PCI%(2*NRB));sym=[]
    for i in range(4):
        k0=(kb+(i*NRB//2)*6)%600
        ks=[q for q in range(k0,k0+6) if q%3!=PCI%3]
        for a,b in((0,1),(2,3)):
            r0,r1=g[ks[a]],g[ks[b]];h0=(hs[0][ks[a]]+hs[0][ks[b]])/2;h1=(hs[1][ks[a]]+hs[1][ks[b]])/2
            sym+=[np.conj(h0)*r0+h1*np.conj(r1),np.conj(h0)*r1-h1*np.conj(r0)]
    sy=np.array(sym);soft=np.empty(32);soft[0::2]=sy.real;soft[1::2]=sy.imag
    soft*=1-2.0*gold((ns//2+1)*(2*PCI+1)*512+PCI,32)
    sc={c:float((soft*(1-2*np.array((b*11)[:32]))).sum()/np.abs(soft).sum()) for c,b in code.items()}
    cf.append(max(sc.items(),key=lambda z:z[1]))
S=np.mean([a for a,_ in snr],0);E=np.mean([b for _,b in snr],0);db=10*np.log10(S/E)
print('CRS SNR dB by 5-RB group',np.round([np.mean(db[i:i+10]) for i in range(0,98,10)],1))
print('CRS level dB by 5-RB group',np.round([10*np.log10(np.mean(S[i:i+10])) for i in range(0,98,10)],1))
c=[a for a,_ in cf];print('CFI counts',{q:c.count(q) for q in(1,2,3)},'mean score',np.mean([b for _,b in cf]),'min',min(b for _,b in cf))
