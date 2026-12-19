"""Read static collision from a local, unmodified 360 cache for bot tests.

See port/data/{cache_swap,resource_swap}.cpp, structure_bsp_tag.h and
collision_bsp_types.h. Stream the needed section of a DEFLATE resource page.
No textures, render meshes, exported assets or player recordings. Reject
unsupported layouts instead of treating missing geometry as open space.
"""
import math
from pathlib import Path
import struct
import zlib

MASK = (1 << 29)-1
MAX_RESOURCE = 32 << 20


def checked(condition, why):
    if not condition:
        raise ValueError(why)


def page_slice(stream, start, compressed, size, codec, offset, needed):
    """Bound the inflate working set independently of the shared page size."""
    checked(0 < needed <= MAX_RESOURCE and 0 <= offset <= size-needed and size <= 1 << 30, "collision page range")
    if codec == -1:
        stream.seek(start+offset)
        buf = stream.read(needed)
        checked(len(buf) == needed, "short uncompressed page")
        return buf
    checked(codec == 0 and 0 < compressed <= 1 << 30, "unsupported resource codec")
    stream.seek(start)
    dec = zlib.decompressobj(-15)
    buf = bytearray()
    at = 0
    while compressed and len(buf) < needed:
        data = stream.read(min(compressed, 32768))
        checked(data, "truncated resource page")
        compressed -= len(data)
        while data and len(buf) < needed:
            part = dec.decompress(data, 131072)
            data = dec.unconsumed_tail
            stop = at + len(part)
            checked(stop <= size, "invalid expanded size")
            if stop > offset:
                buf.extend(part[max(0,offset-at):offset+needed-at])
            at = stop
    checked(len(buf) == needed, "short collision resource")
    return buf


class Cache:
    def __init__(self, stream):
        self.file = stream
        h = self.read(0, 0x4ac)
        checked(h[:4] == b"head", "expected a big-endian retail cache")
        word = lambda offset: struct.unpack_from(">I",h,offset)[0]
        self.base, self.length = word(0x2e8), word(0x18)
        self.pages, self.tags = [(word(0x46c+i*4)+word(0x47c+i*8)) & 0xffffffff for i in (1,2)]
        table = self.va(word(16))
        ng,groups,n,tags = self.unpack(table,"4I")
        checked(self.read(table+36,4)==b"tags" and 0 < ng < 1024 and 0 < n <= 65536, "tag table")
        self.tags_table,self.tags_count=self.va(tags),n
        names = self.read(self.va(groups),ng*16)
        ids = self.read(self.va(tags),8*n)
        self.structures = []
        self.zone = self.layout = self.map_id = None
        for i,(g,_,addr) in enumerate(struct.iter_unpack(">HHI",ids)):
            key = names[g*16:g*16+4]
            if not addr:
                continue
            if key == b"scnr":
                self.scenario = self.va(addr)
                self.map_id, = self.unpack(self.scenario+8,"i")
            if key == b"zone":
                self.zone = self.va(addr)
            if key == b"play":
                self.layout = self.va(addr)
            if key == b"sbsp":
                self.structures.append((i,self.va(addr)))
        checked(self.zone and self.layout and self.structures, "missing structure resources")

    def read(self, offset, n):
        checked(0 <= n <= MAX_RESOURCE, "cache read outside limit")
        self.file.seek(offset)
        s = self.file.read(n)
        checked(len(s) == n, "truncated cache")
        return s

    def unpack(self, offset, fmt):
        return struct.unpack(">"+fmt,self.read(offset,struct.calcsize(">"+fmt)))

    def va(self, address):
        checked(self.base <= address < self.base+self.length, "tag address")
        return self.tags+address-self.base

    def element(self, block, index, stride):
        count,ptr = self.unpack(block,"2I")
        checked(0 <= index < count,"resource index")
        return self.va(ptr+index*stride)

    def starts(self):
        count,ptr=self.unpack(self.scenario+0x254,"2I")
        checked(0<count<=320,"missing or unsupported player starts")
        starts=[self.unpack(self.va(ptr+i*24),"3f") for i in range(count)]
        checked(all(abs(x)<1e5 for row in starts for x in row),"invalid player start")
        return starts

    def markers(self, *, spawn_only=False):
        """Static multiplayer markers, without players, pickups or a saved survey.

        scenario_tag.h and scenario_map_variant_types.h describe the two
        placement arrays. object_definitions.h supplies the multiplayer block.
        These are layout hints only. Game mode and Forge can change them.
        """
        placed=[]
        for field,stride in ((0xbc,0xb4),(0x5e8,0xb0)):
            count,objects=self.unpack(self.scenario+field,"2I")
            np,palette=self.unpack(self.scenario+field+12,"2I")
            checked(count<=4096 and np<=4096,"scenario placement count")
            kinds={}
            for i in range(np):
                tag,=self.unpack(self.va(palette+i*0x30)+12,"I")
                if tag==0xffffffff:
                    continue
                checked((tag&0xffff)<self.tags_count,"object tag reference")
                addr,=self.unpack(self.tags_table+(tag&0xffff)*8+4,"I")
                if not addr:
                    continue
                n,ptr=self.unpack(self.va(addr)+0xec,"2I")
                if n:
                    kinds[i],=self.unpack(self.va(ptr)+2,"B")
            for i in range(count):
                base=self.va(objects+i*stride)
                index,=self.unpack(base,"h")
                kind=kinds.get(index,-1)
                # spawn point through juggernaut destination, as in sv_begin.
                if 12<=kind<=23 and (not spawn_only or kind == 12):
                    p=self.unpack(base+8,"3f")
                    checked(all(abs(v)<1e5 for v in p),"invalid marker coordinates")
                    placed.append(p)
        checked(0<len(placed)<=320,"missing or unsupported multiplayer markers")
        return placed

    def bsp(self, tag, loc):
        handle, = self.unpack(loc+0x37c,"I")
        entry = self.element(self.zone+0x58,handle&65535,64)
        item = self.read(entry,64)
        checked(item[:4] == b"sbsp" and struct.unpack_from(">H",item,14)[0]==tag,"structure owner")
        cd,n = struct.unpack_from(">2I",item,0x14)
        segment,root,nfix,fixes = struct.unpack_from(">H3I",item,0x22)
        total,_,_,start = self.unpack(self.zone+0x13c,"4I")
        checked(cd+n <= total and nfix < 200000 and root>>29 == 1,"structure control data")
        ctrl = self.read(self.va(start+cd),n)
        refs = dict(struct.iter_unpack(">II",self.read(self.va(fixes),nfix*8)))
        def control(block):
            count, = struct.unpack_from(">I",ctrl,block)
            if not count:
                return 0,0
            addr = refs[block+4]
            checked(addr >> 29 == 1 and count <= 4096,"collision control block")
            return addr&MASK,count
        primary,nmain = control(root&MASK)
        definitions,ndef = control((root&MASK)+12)
        checked(nmain>0,"empty structure")
        page_id,_,offset = self.unpack(self.element(self.layout+0x30,segment,16),"2HI")
        info = self.element(self.layout+0x18,page_id,88)
        codec,shared,_,file_off,comp,size = self.unpack(info+3,"bhH3I")
        checked(shared == -1,"shared collision page is unsupported")
        blocks = {}
        needed = 0
        for base,count,stride in ((primary,nmain,96),(definitions+20,ndef,184)):
            for i in range(count):
                at = base+i*stride
                rows = []
                for field,width in ((60,12),(72,12),(84,16)):
                    nrow, = struct.unpack_from(">I",ctrl,at+field)
                    ref = refs.get(at+field+4,0)
                    checked(nrow<=65536 and (not nrow or ref>>29==2),"unexpected collision block")
                    addr = ref&MASK
                    rows.append((addr,nrow))
                    if nrow:
                        needed=max(needed,addr+nrow*width)
                blocks[at]=rows
        # Preserve a single instance definition, even for repeated props.
        page = page_slice(self.file,self.pages+file_off,comp,size,codec,offset,needed)
        for i in range(nmain):
            yield page,blocks[primary+i*96],None
        count,addr = self.unpack(loc+0x1b0,"2I")
        checked(count <= 65536,"instance count")
        for i in range(count):
            *matrix,definition,flags = self.unpack(self.va(addr+i*120),"13f2H")
            checked(definition<ndef and all(math.isfinite(v) for v in matrix),"instance transform")
            yield page,blocks[definitions+20+definition*184],matrix


def faces(page, rows, matrix, bounds=None):
    (fs,nf),(es,ne),(vs,nv) = rows
    if nf == 0:
        return
    checked(nv >= 3 and ne >= 3,"empty collision mesh")
    pts=[]
    for i in range(nv):
        x,y,z = struct.unpack_from(">3f",page,vs+i*16)
        if matrix:
            m=matrix
            p=tuple(m[10+k]+m[0]*(m[1+k]*x+m[4+k]*y+m[7+k]*z) for k in range(3))
        else:
            p=x,y,z
        checked(all(abs(t)<1e6 for t in p),"invalid collision coordinates")
        pts.append(p)
    if bounds and outside(pts,bounds):
        return
    for face in range(nf):
        start, = struct.unpack_from(">H",page,fs+12*face+2)
        k = start
        polygon=[]
        while True:
            checked(k<ne and len(polygon)<512,"invalid collision edge loop")
            row=struct.unpack_from(">6H",page,es+12*k)
            side=int(row[5]==face)
            checked(row[4+side]==face and row[side]<nv,"invalid collision edge reference")
            polygon.append(pts[row[side]])
            k=row[2+side]
            if k==start:
                break
        if not bounds or not outside(polygon,bounds):
            yield polygon


def outside(pts,bounds):
    return any(all(p[k]<bounds[k] for p in pts) or all(p[k]>bounds[k+3] for p in pts) for k in range(3))


def polygons(path,bounds=None):
    with Path(path).open("rb") as f:
        cache=Cache(f)
        for tag,loc in cache.structures:
            for page,rows,matrix in cache.bsp(tag,loc):
                yield from faces(page,rows,matrix,bounds)
