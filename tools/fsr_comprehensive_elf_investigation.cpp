// FSR Comprehensive ELF Investigation — CxxDroid / Android
// Read-only analyzer for libGTASA.so + libSaFsr32.so.
// C++17, no external libraries. Writes a report directly to Download.
#include <elf.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

struct Seg { uint32_t off, va, filesz, memsz, flags; };
struct Sym { std::string name; uint32_t value, size; uint8_t info, other; uint16_t shndx; };
struct Hit { uint32_t from, to; std::string kind; };

static uint16_t u16(const std::vector<uint8_t>& b, size_t p) {
    return p + 2 <= b.size() ? (uint16_t)(b[p] | (b[p+1] << 8)) : 0;
}
static uint32_t u32(const std::vector<uint8_t>& b, size_t p) {
    return p + 4 <= b.size() ? (uint32_t)b[p] | ((uint32_t)b[p+1]<<8) |
        ((uint32_t)b[p+2]<<16) | ((uint32_t)b[p+3]<<24) : 0;
}
static std::string hx(uint64_t v) {
    std::ostringstream s; s << "0x" << std::hex << std::uppercase << v; return s.str();
}
static std::string trimName(const char* p, size_t n) {
    size_t z = 0; while (z < n && p[z]) ++z; return std::string(p, z);
}
struct ELF {
    std::string path, label;
    std::vector<uint8_t> b;
    std::vector<Seg> segs;
    std::vector<Sym> syms;
    bool valid=false, is32=false, little=false, arm=false;
    uint32_t machine=0, type=0, entry=0;
    std::string error;

    bool load(const std::string& p, const std::string& l) {
        path=p; label=l;
        std::ifstream f(p.c_str(), std::ios::binary);
        if(!f){ error="Cannot open file"; return false; }
        b.assign(std::istreambuf_iterator<char>(f), {});
        if(b.size()<sizeof(Elf32_Ehdr)){ error="File too small"; return false; }
        if(std::memcmp(b.data(), ELFMAG, SELFMAG)!=0){ error="Not ELF"; return false; }
        is32=b[EI_CLASS]==ELFCLASS32; little=b[EI_DATA]==ELFDATA2LSB;
        if(!is32 || !little){ error="Expected ELF32 little-endian"; return false; }
        machine=u16(b,18); type=u16(b,16); entry=u32(b,24);
        if(machine!=EM_ARM){ error="ELF machine is not ARM32"; return false; }
        uint32_t phoff=u32(b,28), shoff=u32(b,32);
        uint16_t phents=u16(b,42), phnum=u16(b,44), shents=u16(b,46), shnum=u16(b,48), shstr=u16(b,50);
        if(phents>=sizeof(Elf32_Phdr) && phoff<b.size()) {
            for(unsigned i=0;i<phnum && phoff+(i+1)*phents<=b.size();++i){
                size_t q=phoff+i*phents; if(u32(b,q)!=PT_LOAD) continue;
                Seg s{u32(b,q+4),u32(b,q+8),u32(b,q+16),u32(b,q+20),u32(b,q+24)};
                if((uint64_t)s.off+s.filesz<=b.size()) segs.push_back(s);
            }
        }
        std::vector<Elf32_Shdr> sh;
        if(shents>=sizeof(Elf32_Shdr) && shoff<b.size()) {
            for(unsigned i=0;i<shnum && shoff+(i+1)*shents<=b.size();++i){
                size_t q=shoff+i*shents;
                Elf32_Shdr x{}; x.sh_name=u32(b,q); x.sh_type=u32(b,q+4); x.sh_flags=u32(b,q+8);
                x.sh_addr=u32(b,q+12); x.sh_offset=u32(b,q+16); x.sh_size=u32(b,q+20);
                x.sh_link=u32(b,q+24); x.sh_info=u32(b,q+28); x.sh_addralign=u32(b,q+32); x.sh_entsize=u32(b,q+36);
                sh.push_back(x);
            }
        }
        for(size_t si=0;si<sh.size();++si){
            const auto& st=sh[si];
            if(st.sh_type!=SHT_SYMTAB && st.sh_type!=SHT_DYNSYM) continue;
            if(st.sh_link>=sh.size() || st.sh_entsize<sizeof(Elf32_Sym) ||
               (uint64_t)st.sh_offset+st.sh_size>b.size()) continue;
            const auto& str=sh[st.sh_link];
            if((uint64_t)str.sh_offset+str.sh_size>b.size()) continue;
            for(uint32_t q=0;q+sizeof(Elf32_Sym)<=st.sh_size;q+=st.sh_entsize){
                size_t o=st.sh_offset+q;
                uint32_t no=u32(b,o), val=u32(b,o+4), sz=u32(b,o+8);
                uint8_t inf=b[o+12], oth=b[o+13]; uint16_t ndx=u16(b,o+14);
                std::string name;
                if(no<str.sh_size) name=trimName((const char*)b.data()+str.sh_offset+no,str.sh_size-no);
                if(!name.empty()) syms.push_back({name,val,sz,inf,oth,ndx});
            }
        }
        valid=true; return true;
    }
    bool vaToOff(uint32_t va, size_t need, size_t& off) const {
        for(const auto& s:segs) if(va>=s.va && (uint64_t)va+need<=(uint64_t)s.va+s.filesz){
            off=(size_t)s.off+(va-s.va); return off+need<=b.size();
        }
        return false;
    }
    const Sym* exact(const std::string& n) const {
        for(const auto& s:syms) if(s.name==n) return &s; return nullptr;
    }
    std::vector<const Sym*> matches(const std::vector<std::string>& terms) const {
        std::vector<const Sym*> out;
        for(const auto& s:syms) {
            for(const auto& t:terms) if(s.name.find(t)!=std::string::npos){ out.push_back(&s); break; }
        }
        std::sort(out.begin(),out.end(),[](auto a,auto b){return a->value<b->value;});
        out.erase(std::unique(out.begin(),out.end(),[](auto a,auto b){return a->name==b->name && a->value==b->value;}),out.end());
        return out;
    }
    const Sym* owner(uint32_t addr) const {
        const Sym* best=nullptr; uint32_t a=addr&~1u;
        for(const auto& s:syms) if(ELF32_ST_TYPE(s.info)==STT_FUNC && s.value){
            uint32_t v=s.value&~1u;
            if(s.size && a>=v && (uint64_t)a<v+s.size && (!best || s.size<best->size)) best=&s;
        }
        return best;
    }
    bool executable(uint32_t va, size_t len=2) const {
        for(const auto& s:segs) if((s.flags&PF_X) && va>=s.va && (uint64_t)va+len<=(uint64_t)s.va+s.filesz) return true;
        return false;
    }
    void printSummary(FILE* o) const {
        fprintf(o,"\n===== %s =====\nPath: %s\nSize: %zu bytes\nELF32 LE ARM: YES\nType: %u Entry: %s\n",
            label.c_str(),path.c_str(),b.size(),type,hx(entry).c_str());
        fprintf(o,"LOAD segments: %zu | symbols: %zu\n",segs.size(),syms.size());
        for(const auto& s:segs) fprintf(o,"  VA=%s OFF=%s FILE=%s MEM=%s FLAGS=%s%s\n",
            hx(s.va).c_str(),hx(s.off).c_str(),hx(s.filesz).c_str(),hx(s.memsz).c_str(),hx(s.flags).c_str(),(s.flags&PF_X)?" EXEC":"");
    }
    void printSymbol(FILE* o,const Sym& s) const {
        uint32_t v=s.value&~1u;
        size_t off=0; bool mapped=vaToOff(v, std::min<uint32_t>(s.size? s.size:16,32),off);
        fprintf(o,"  %s\n    value=%s (raw=%s) size=%u type=%u bind=%u %s",
            s.name.c_str(),hx(v).c_str(),hx(s.value).c_str(),s.size,ELF32_ST_TYPE(s.info),ELF32_ST_BIND(s.info),(s.value&1)?"THUMB":"");
        if(mapped) fprintf(o," fileoff=%s",hx(off).c_str());
        fprintf(o,"\n");
        if(mapped && (ELF32_ST_TYPE(s.info)==STT_FUNC || s.size)){
            size_t n=std::min<size_t>(s.size?s.size:24,48);
            fprintf(o,"    bytes:");
            for(size_t i=0;i<n && off+i<b.size();++i) fprintf(o," %02X",b[off+i]);
            fprintf(o,"\n");
        }
    }
};

static bool thumbBL(uint16_t a,uint16_t c,int32_t& disp,bool& blx){
    if((a&0xF800)!=0xF000 || (c&0xC000)!=0xC000) return false;
    bool isBL=(c&0x1000)!=0; bool isBLX=!isBL;
    if(!isBL && (c&0x1000)) return false;
    uint32_t S=(a>>10)&1, J1=(c>>13)&1, J2=(c>>11)&1;
    uint32_t I1=(~(J1^S))&1, I2=(~(J2^S))&1;
    uint32_t imm10=a&0x3FF, imm11=c&0x7FF;
    uint32_t x=(S<<24)|(I1<<23)|(I2<<22)|(imm10<<12)|(imm11<<1);
    disp=(int32_t)(x<<7)>>7; blx=isBLX; return true;
}
static std::vector<Hit> scanCalls(const ELF& e, const std::set<uint32_t>& targets) {
    std::vector<Hit> hits;
    for(const auto& seg:e.segs){
        if(!(seg.flags&PF_X) || seg.filesz<4) continue;
        size_t start=seg.off, end=std::min<size_t>(e.b.size(),(size_t)seg.off+seg.filesz);
        // Thumb-2 BL/BLX; scan halfword boundaries. A match is a candidate, not a full disassembly proof.
        for(size_t p=start;p+4<=end;p+=2){
            uint16_t h1=u16(e.b,p), h2=u16(e.b,p+2); int32_t d=0; bool blx=false;
            if(!thumbBL(h1,h2,d,blx)) continue;
            uint32_t pc=seg.va+(uint32_t)(p-start);
            uint32_t target=(pc+4+d)&~(blx?3u:1u);
            if(targets.count(target)) hits.push_back({pc,target,blx?"THUMB BLX candidate":"THUMB BL candidate"});
        }
        // ARM-state BL immediate (condition + 1011 in bits 27:24).
        for(size_t p=(start+3)&~(size_t)3;p+4<=end;p+=4){
            uint32_t ins=u32(e.b,p);
            if((ins&0x0F000000)==0x0B000000){
                int32_t d=(int32_t)(ins<<8)>>6;
                uint32_t pc=seg.va+(uint32_t)(p-start);
                uint32_t target=pc+8+d;
                if(targets.count(target)) hits.push_back({pc,target,"ARM BL candidate"});
            }
        }
    }
    return hits;
}
static void printTargets(FILE* o,const ELF& e,const std::vector<std::string>& names){
    fprintf(o,"\n===== TARGET SYMBOL INVENTORY =====\n");
    auto m=e.matches(names);
    for(auto s:m) e.printSymbol(o,*s);
    if(m.empty()) fprintf(o,"  No matching symbols found (may be stripped or differently named).\n");
}
static void analyzeCallers(FILE* o,const ELF& e,const std::vector<std::string>& names){
    fprintf(o,"\n===== CALLER CROSS-REFERENCES (validated encoding candidates) =====\n");
    std::set<uint32_t> targets;
    std::map<uint32_t,std::string> targetNames;
    for(auto s:e.matches(names)){ uint32_t v=s->value&~1u; targets.insert(v); targetNames[v]=s->name; }
    if(targets.empty()){ fprintf(o,"No target symbols available for branch scan.\n"); return; }
    auto hits=scanCalls(e,targets);
    fprintf(o,"Branch candidates found: %zu\n",hits.size());
    std::set<uint32_t> seen;
    for(const auto& h:hits){
        const Sym* own=e.owner(h.from);
        uint32_t key=own?own->value:h.from;
        if(seen.insert((key<<1)^h.to).second){
            fprintf(o,"  %s -> %s at %s [%s] caller=%s\n",own?own->name.c_str():"<unknown function>",
                targetNames[h.to].c_str(),hx(h.from).c_str(),h.kind.c_str(),own?hx(own->value&~1u).c_str():"unknown");
        }
    }
    fprintf(o,"NOTE: branch decoding is candidate-level; inspect surrounding bytes before treating a hit as a proven call edge.\n");
}
static void scanStrings(FILE* o,const ELF& e,const std::vector<std::string>& terms){
    fprintf(o,"\n===== RELEVANT ASCII STRINGS =====\n");
    unsigned found=0;
    for(size_t i=0;i<e.b.size();){
        if(e.b[i]<32 || e.b[i]>126){++i;continue;}
        size_t j=i; while(j<e.b.size() && e.b[j]>=32 && e.b[j]<=126 && j-i<512) ++j;
        if(j-i>=4){
            std::string s((const char*)e.b.data()+i,j-i); bool ok=false;
            for(const auto& t:terms) if(s.find(t)!=std::string::npos){ok=true;break;}
            if(ok){ fprintf(o,"  fileoff=%s \"%s\"\n",hx(i).c_str(),s.c_str()); if(++found>=250) break; }
        }
        i=(j>i)?j:i+1;
    }
    if(!found) fprintf(o,"  No matching strings found.\n");
}
static void scanGLSymbols(FILE* o,const ELF& e){
    const std::vector<std::string> gl={
      "glBindFramebuffer","glGenFramebuffers","glDeleteFramebuffers","glFramebufferTexture2D",
      "glCheckFramebufferStatus","glViewport","glBlitFramebuffer","glBindTexture",
      "glTexImage2D","glDrawArrays","glDrawElements","glUseProgram","glDispatchCompute",
      "glMemoryBarrier","eglSwapBuffers","eglCreateContext","eglMakeCurrent"
    };
    fprintf(o,"\n===== OPENGL / EGL SYMBOLS =====\n");
    auto m=e.matches(gl);
    for(auto s:m) e.printSymbol(o,*s);
    if(m.empty()) fprintf(o,"  No named GL/EGL symbols; calls may be dynamically resolved or stripped.\n");
}
static void printDisasmWindow(FILE* o,const ELF& e,const std::vector<std::string>& names){
    fprintf(o,"\n===== TARGET FUNCTION WINDOWS =====\n");
    auto m=e.matches(names); unsigned count=0;
    for(auto s:m){
        if(ELF32_ST_TYPE(s->info)!=STT_FUNC || !s->size) continue;
        size_t off=0; uint32_t va=s->value&~1u;
        if(!e.vaToOff(va,std::min<uint32_t>(s->size,1),off)) continue;
        size_t n=std::min<size_t>(s->size,160);
        fprintf(o,"\n%s @ %s size=%u (first %zu bytes)\n",s->name.c_str(),hx(va).c_str(),s->size,n);
        for(size_t k=0;k<n;k+=16){
            fprintf(o,"  %s :",hx(va+k).c_str());
            for(size_t z=k;z<std::min(n,k+16);++z) fprintf(o," %02X",e.b[off+z]);
            fprintf(o,"\n");
        }
        if(++count>=80) break;
    }
    if(!count) fprintf(o,"  No sized target functions mapped.\n");
}
static void analyze(FILE* out,const ELF& e,bool isGame){
    e.printSummary(out);
    const std::vector<std::string> renderTerms={
      "RQRenderTarget","emu_BindAltRenderTarget","emu_FlushAltRenderTarget","emu_SwapAltRenderTarget",
      "emu_SetAltRenderTarget","emu_DropAltRenderTarget","emu_IsAltRenderTarget","emu_BindShadowRenderTarget",
      "RwCameraBeginUpdate","RwCameraEndUpdate","RwCameraShowRaster","psCameraBeginUpdate","psCameraShowRaster",
      "RenderScene","NewTileRendererCB","GraphicsThread","rqTargetSelect","RQ_Command_rqTargetSelect",
      "glBindFramebuffer","glViewport","glFramebufferTexture2D","glBlitFramebuffer",
      "ES2RenderTarget","backBuffer","NoRenderTarget","selected"
    };
    const std::vector<std::string> fsrTerms={
      "FSR","EASU","RCAS","Fsr","fsr","easu","rcas","Initialize","Process","Render",
      "eglSwapBuffers","glBindFramebuffer","glViewport","glFramebufferTexture2D","glBlitFramebuffer",
      "glDispatchCompute","glMemoryBarrier","glUseProgram","glShaderSource","glCompileShader",
      "glCreateShader","glCreateProgram","glGenTextures","glTexImage2D"
    };
    if(isGame){
        printTargets(out,e,renderTerms);
        analyzeCallers(out,e,renderTerms);
        printDisasmWindow(out,e,renderTerms);
        scanGLSymbols(out,e);
        scanStrings(out,{"RenderWare","RenderQueue","RenderScene","AltRenderTarget","Framebuffer","framebuffer","camera","FSR","EASU","RCAS"});
    } else {
        printTargets(out,e,fsrTerms);
        analyzeCallers(out,e,fsrTerms);
        printDisasmWindow(out,e,fsrTerms);
        scanGLSymbols(out,e);
        scanStrings(out,{"FSR","EASU","RCAS","shader","compute","framebuffer","viewport","render","fallback","context"});
    }
}
int main(){
    std::string gamePath, fsrPath;
    std::cout << "Path libGTASA.so [/storage/emulated/0/libGTASA.so]: ";
    std::getline(std::cin,gamePath);
    if(gamePath.empty()) gamePath="/storage/emulated/0/libGTASA.so";
    std::cout << "Path libSaFsr32.so [/storage/emulated/0/libSaFsr32.so]: ";
    std::getline(std::cin,fsrPath);
    if(fsrPath.empty()) fsrPath="/storage/emulated/0/libSaFsr32.so";
    const std::string outPath="/storage/emulated/0/Download/FSR_COMPREHENSIVE_REPORT.txt";
    ELF game,fsr;
    bool a=game.load(gamePath,"libGTASA.so");
    bool b=fsr.load(fsrPath,"libSaFsr32.so");
    FILE* out=std::fopen(outPath.c_str(),"wb");
    if(!out){ std::cerr<<"Cannot create report at "<<outPath<<"\n"; return 2; }
    fprintf(out,"AML FSR — COMPREHENSIVE TWO-ELF INVESTIGATION\nRead-only analysis. No binary modification.\nC++17 self-contained scanner.\n");
    fprintf(out,"Purpose: map GTA SA RenderWare/RenderQueue/alternate-target path and compare FSR plugin symbols/GL path.\n");
    if(!a) fprintf(out,"\nERROR loading libGTASA.so: %s (%s)\n",game.error.c_str(),gamePath.c_str());
    else analyze(out,game,true);
    if(!b) fprintf(out,"\nERROR loading libSaFsr32.so: %s (%s)\n",fsr.error.c_str(),fsrPath.c_str());
    else analyze(out,fsr,false);
    fprintf(out,"\n===== COMBINED INTERPRETATION CHECKLIST =====\n");
    fprintf(out,"1. Check whether RQRenderTarget::Select has callers with non-null target paths; null-only runtime traces must not be mistaken for private scene FBO use.\n");
    fprintf(out,"2. Compare emu_* alternate-target functions with RenderWare camera entry points and GraphicsThread command queue.\n");
    fprintf(out,"3. Compare GL/EGL symbols and call-site candidates in both binaries; a symbol import alone does not prove runtime execution.\n");
    fprintf(out,"4. A viable FSR scene hook must identify the actual scene color source, dimensions, format, lifetime, and final presentation consumer.\n");
    fprintf(out,"5. This tool does not emulate full ARM/Thumb disassembly, recover indirect calls, or prove runtime execution. It reports encoded branch candidates and raw bytes for manual verification.\n");
    fprintf(out,"\nRESULT: %s\n",a&&b?"Both ELF files parsed successfully.":"One or both ELF files failed to parse; correct the paths and rerun.");
    std::fclose(out);
    std::cout << "\nFinished. Report saved:\n" << outPath << "\n";
    std::cout << "GTASA: " << (a?"OK":"FAILED") << " | FSR: " << (b?"OK":"FAILED") << "\n";
    return (a&&b)?0:1;
}