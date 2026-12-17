"""Check the compiled lookup and replay each exported policy against its survey."""
import json
import subprocess
import tempfile
from pathlib import Path

from lab import HEADER, WAYPOINT, SDK, compile_lab, graph_data
from live_profiles import PAD
from sweep import MODES, choose

CHECK = r"""
#define _CRT_SECURE_NO_WARNINGS 1
#include <cstdio>
#include <vector>
#include "mp_bots_profile_lookup.inl"
int main(int argc,char **argv) {
    if (argc!=2) return 1;
    FILE *f=fopen(argv[1],"rb");
    if (!f) return 2;
    int map,n,tail,count;
    if (scanf("%d%d%d%d",&map,&n,&tail,&count)!=4) return 3;
    std::vector<unsigned char> bytes(n+tail);
    if (fread(bytes.data(),1,bytes.size(),f)!=bytes.size()) return 4;
    auto bind=[&](int id){bot_profile_bind(id,bytes.data(),n,bytes.data()+n,tail);};
    bind(map);
    if (g_bot_profile_count!=count) return 5;
    for (int i=0;i<count;i++) {
        int a,b,k,m;
        if (scanf("%d%d%d%d",&a,&b,&k,&m)!=4 || bot_profile_mode(a,b,k)!=m ||
            bot_profile_mode(a,b,k+10) || bot_profile_mode(-1,b,k)) return 6;
    }
    bind(-1);
    if (g_bot_profile_count) return 7;
    bytes.back()^=1;
    bind(map);
    return g_bot_profile_count?8:0;
}
"""


def verify(folder,report,tmp,exe,check):
    profiles=json.loads((report/"profiles.json").read_text())
    checked=0
    for item in json.loads((report/"coverage.json").read_text())["surveys"]:
        rows=[r for r in profiles if all(r[k]==item[k] for k in ("map","graph","surface"))]
        path=folder/item["cache"]
        g=graph_data(path)
        data=path.read_bytes()
        n=WAYPOINT*len(g["nodes"])
        payload=data[HEADER:HEADER+n]+data[HEADER+n+PAD:]
        raw=tmp/"raw.bin"
        raw.write_bytes(payload)
        kinds={s[:2]:s[2] for s in reversed(g["specials"])}
        requests=[f'{g["map"]} {n} {len(payload)-n} {len(rows)}']
        for r in rows:
            a,b=r["route"]
            m=next(i for i,p in MODES.items() if p==r["policy"])
            requests.append(f"{a} {b} {kinds[a,b]} {m}")
        subprocess.run([check,raw],input="\n".join(requests)+"\n",text=True,check=True)
        if not rows:
            continue
        floor=tmp/"floor.bin"
        floor.write_bytes(g["surface"])
        data=g["stdin"]+"".join("%d %d\n"%tuple(r["route"]) for r in rows)
        lines=subprocess.check_output([exe,floor,"sweep"],input=data,text=True).splitlines()
        for r,line in zip(rows,lines,strict=True):
            a,b,k,*values,origin=map(int,line.split())
            result=choose(k,values)
            if origin or [a,b]!=r["route"] or not result or any(r[key]!=v for key,v in result.items()):
                raise ValueError((path,r,result))
            checked+=1
    if checked!=len(profiles):
        raise ValueError("Unmatched profile")
    print(checked,"verified")


if __name__=="__main__":
    import sys
    with tempfile.TemporaryDirectory() as name:
        tmp=Path(name)
        check=tmp/"lookup.exe"
        subprocess.run(["clang++","-std=c++17","-I",SDK,"-x","c++","-","-o",check],input=CHECK,text=True,check=True)
        exe=compile_lab(tmp,"clang++",True)
        for folder,report in zip(sys.argv[1::2],sys.argv[2::2],strict=True):
            verify(Path(folder),Path(report),tmp,exe,check)
