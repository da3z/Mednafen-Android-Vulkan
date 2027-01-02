#!/usr/bin/env python3
"""Legalize storage-only small constants in the bundled paraLLEl-RDP bank.

SPIR-V storage8/storage16 permit UConvert followed by Store, but do not
permit OpConstant of those widths without Int8/Int16 arithmetic capabilities.
Keep the same stored bits without requiring those optional capabilities.
No external shader compiler is needed to reproduce the build.
"""
import pathlib, re, sys

def legalize(words):
    instructions=[]; pos=5
    while pos<len(words):
        count=words[pos]>>16
        assert count and pos+count<=len(words)
        instructions.append(words[pos:pos+count]);pos+=count
    caps={i[1] for i in instructions if i[0]&65535==17}
    types={i[1]:i[2] for i in instructions if i[0]&65535==21}
    constants={i[2]:i[1] for i in instructions if i[0]&65535==43 and
               ((types.get(i[1])==8 and 39 not in caps) or
                (types.get(i[1])==16 and 22 not in caps))}
    if not constants:return words
    uint=next(i[1] for i in instructions if i[0]&65535==21 and i[2:]==[32,0])
    out=words[:5];bound=words[3]
    for inst in instructions:
        op=inst[0]&65535
        if op==43 and inst[2] in constants:
            inst=inst[:];inst[1]=uint
        elif op==62 and inst[2] in constants:
            inst=inst[:]
            out.extend([(4<<16)|113,constants[inst[2]],bound,inst[2]]) # OpUConvert
            inst[2]=bound;bound+=1
        out.extend(inst)
    out[3]=bound
    return out

def main(root):
    r=pathlib.Path(root)/'mupen64plus-video-paraLLEl/parallel-rdp/parallel-rdp'
    h=r/'shaders/slangmosh.h';c=r/'shader_bank.c'
    text=h.read_text();start=text.index('static const uint32_t spirv_bank[]');end=text.index('\n};',start)+3
    words=[int(x,16) for x in re.findall(r'0x([0-9a-f]+)',text[start:end])]
    code=c.read_text();entries=sorted(set((int(a),int(b)) for a,b in re.findall(r'spirv_bank \+ (\d+), (\d+)',code)))
    out=[];mapping={};changed=0
    for offset,size in entries:
        assert offset==sum(x[1]//4 for x in entries if x[0]<offset)
        original=words[offset:offset+size//4];fixed=legalize(original)
        mapping[(offset,size)]=(len(out),len(fixed)*4);out.extend(fixed);changed+=fixed!=original
    assert len(words)==sum(size//4 for _,size in entries)
    def remap(s):
        return re.sub(r'spirv_bank \+ (\d+), (\d+)',lambda m:'spirv_bank + %d, %d'%mapping[tuple(map(int,m.groups()))],s)
    table='static const uint32_t spirv_bank[] =\n{\n'+''.join('\t'+''.join('0x%08xu, '%w for w in out[i:i+8])+'\n' for i in range(0,len(out),8))+'};'
    h.write_text(remap(text[:start]+table+text[end:]));c.write_text(remap(code))
    print('Legalized %d storage-only SPIR-V modules'%changed)
if __name__=='__main__':main(sys.argv[1])

