"""Differential test of the optional pre-filter observer, with synthetic inputs."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from tools.probe import NOISE, LEVELS, signal, rrc
from tools.simulate import run

def cases():
    for trial in range(64):
        symbols, samples = signal(trial)
        for inverted in (False, True):
            if inverted:
                # Move the sync across a block edge, leaving room for the FIR tail.
                x = [1600]*147 + [3200-y for y in samples[:-147]]
            else:
                x = samples
            yield x, symbols, trial//16
    for level in (1600,1800,0,-32768,32767):
        for _ in range(2):
            yield [level]*1200, None, None

    # No idle time between the four syncs. The first payload straddles
    # a 1200-sample boundary and two frames finish in the second window.
    burst=[1600.0]*4800
    for frame in range(4):
        symbols,_=signal(frame)
        for i,dibit in enumerate(symbols):
            for k in range(-20,21):
                burst[260+960*frame+5*i+k]+=80*LEVELS[dibit]*rrc(k)
    for start in range(0,len(burst),1200):
        yield list(map(round,burst[start:start+1200])),None,None

def check(host,elf,app):
    trials=list(cases())
    raw=b''.join(struct.pack('<1200h',*x) for x,_,_ in trials)
    traces=[]
    with tempfile.TemporaryDirectory() as tmp:
        path=Path(tmp)/'samples'
        for enabled in (0,1):
            data=struct.pack('<HH',len(trials),enabled)+raw
            path.write_bytes(data)
            native=subprocess.check_output([host],input=data).decode().splitlines()
            arm=run(elf,app,path,timeout=60)
            if len(arm)!=2*len(trials)+1 or native!=arm[::2]:
                raise ValueError('host and ARM observer output differs')
            if not enabled and any(line!='F' for line in native[:-1]):
                raise ValueError('disabled observer emitted a candidate')
            traces.append(arm[1::2])
    if traces[0]!=traces[1]:
        raise ValueError('DMR filter changed')
    for i,line in enumerate(traces[0]):
        if len(line)!=4805 or line[:5]!=f'D{(i+1)*1200%2160:04x}':
            raise ValueError('missing samples or unexpected DMR cursor')
    if not any(int(line[5:],16) for line in traces[0]):
        raise ValueError('empty DMR signal')
    print(f'{len(trials)*1200} DMR output samples identical with observer on/off')
    stats=[[0,0] for _ in NOISE]
    continuous="".join(line[1:] for line in native[-5:-1])
    symbols=[d for i in range(4) for d in signal(i)[0]]
    packed="".join(f"{4*a+b:x}" for a,b in zip(symbols[::2],symbols[1::2]))
    if continuous!=packed: raise ValueError('continuous capture lost frame alignment')
    print('4 consecutive frames recovered across capture boundaries')
    for i,(_,expected,group) in enumerate(trials[:-4]):
        line=native[i]
        if expected is None:
            if line!='F': raise ValueError('constant input triggered sync')
            continue
        if line=='F': continue
        if len(line)!=97 or line[0]!='F': raise ValueError('unexpected frame size')
        bits=int(line[1:],16)
        got=[(bits>>shift)&3 for shift in range(382,-1,-2)]
        if got[:8]!=expected[:8]: continue
        stats[group][0]+=1
        stats[group][1]+=sum(a!=b for a,b in zip(got[8:],expected[8:]))
    for sigma,(count,errors) in zip(NOISE,stats):
        print(f'sigma={sigma}: correct sync {count}/32, raw payload symbol errors {errors}/{count*184}')
    if stats[0]!=[32,0] or stats[1]!=[32,0]:
        raise ValueError('clean or low-noise regression')
    print('10 constant inputs rejected, host and ARM agree')

if __name__=='__main__':
    check(*map(Path,sys.argv[1:]))
