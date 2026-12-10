#include <mod/amlmod.h>
#include <mod/logger.h>
#include <isautils.h>
#include <cstdio>
#include <cstring>
#include "renderer_config.h"

void InstallEGLCreateContextHook();

static ISAUtils* g_utils=nullptr;
static bool g_registered=false;
static char g_path[1024]={0};
static char g_log_path[1024]={0};

static FILE* OpenDiagnosticLog(){
    if(!g_log_path[0])return nullptr;
    return fopen(g_log_path,"a");
}
static const char* kToggle[]={"OFF","ON"};
static const char* kPresets[]={"Performance","Balanced","Quality","Ultra Quality","Native"};

static void SaveConfig(){
    if(!g_path[0]) return;
    char tmp[sizeof(g_path)+8];
    snprintf(tmp,sizeof(tmp),"%s.tmp",g_path);
    FILE* f=fopen(tmp,"w");
    if(!f){logger->Error("[Better Rendering] Cannot write private config file");return;}
    fprintf(f,
        "# Extened Rendering settings\n"
        "[FSR]\nEnabled=%d\nPreset=%d\nSharpness=%d\n"
        "[Utility]\nLog=%s\n",
        GetFsrEnabled()?1:0,(int)GetFsrPreset(),GetFsrSharpness(),
        GetDiagnosticLogEnabled()?"1":"0");
    bool ok=fclose(f)==0;
    if(!ok||rename(tmp,g_path)!=0){
        remove(tmp);
        logger->Error("[GLES3.2] Config save failed");
        return;
    }
    logger->Info("[GLES3.2] Config saved");
}

static void LoadConfig(){
    const char* root=aml->GetDataPath();
    if(root&&root[0]){
        int n=snprintf(g_path,sizeof(g_path),"%s/rendering.ini",root);
        const char* logRoot=aml->GetInternalModsPath();
        if(logRoot&&logRoot[0]){
            char dir[1024];
            int d=snprintf(dir,sizeof(dir),"%s/BetterRendering",logRoot);
            if(d>0&&(size_t)d<sizeof(dir)&&aml->CreateDirRecursive(dir))
                snprintf(g_log_path,sizeof(g_log_path),"%s/Rendering.log",dir);
        }
        if(n<=0||(size_t)n>=sizeof(g_path))g_path[0]=0;
        if(l<=0||(size_t)l>=sizeof(g_log_path))g_log_path[0]=0;
    }
    if(!g_path[0]){
        const char* ext=aml->GetAndroidDataPath();
        if(ext&&ext[0]){
            int n=snprintf(g_path,sizeof(g_path),"%s/rendering.ini",ext);
            if(n<=0||(size_t)n>=sizeof(g_path))g_path[0]=0;
        }
    }
    if(!g_path[0]){logger->Error("[Better Rendering] AML config path unavailable");return;}
    FILE* f=fopen(g_path,"r");
    if(!f){SaveConfig();return;}
    char line[128];
    while(fgets(line,sizeof(line),f)){
        int v;
        if(sscanf(line,"Enabled=%d",&v)==1) SetFsrEnabled(v!=0);
        else if(sscanf(line,"Preset=%d",&v)==1){
            if(v<0||v>4)v=2;
            SetFsrPreset((FsrPreset)v);
        } else if(sscanf(line,"Sharpness=%d",&v)==1){
            if(v<0)v=0;
            if(v>100)v=100;
            SetFsrSharpness(v);
        } else if(strncmp(line,"Log=",4)==0){
            size_t z=strcspn(line+4,"\r\n");
            SetDiagnosticLogEnabled(z>0 && line[4]=='1');
        }
    }
    fclose(f);
    logger->Info("[GLES3.2] Loaded fixed OpenGL ES 3.2; FSR=%s preset=%s; diagnostic log=%s",
        GetFsrEnabled()?"ON":"OFF",GetFsrPresetName(GetFsrPreset()),GetDiagnosticLogEnabled()?"ON":"OFF");
}

static void WriteSettingDiagnostic(const char* event){
    if(!GetDiagnosticLogEnabled()||!g_log_path[0])return;
    FILE* f=OpenDiagnosticLog();
    if(!f)return;
    fprintf(f,"\n=== Rendering Setting Changed ===\nEvent: %s\nFSR enabled: %d\nPreset: %s\nRender scale target: %d%%\nSharpness: %d\n",
        event?event:"unknown",GetFsrEnabled()?1:0,GetFsrPresetName(GetFsrPreset()),
        GetFsrRenderScalePercent(),GetFsrSharpness());
    fclose(f);
}

static void WriteStartupDiagnostic(){
    if(!GetDiagnosticLogEnabled()||!g_path[0])return;
    FILE* f=OpenDiagnosticLog();
    if(!f)return;
#if defined(__aarch64__)
    const char* abi="arm64-v8a";
#elif defined(__arm__)
    const char* abi="armeabi-v7a";
#else
    const char* abi="unknown";
#endif
    fprintf(f,"\n=== Plugin Startup ===\nPlugin: Better Rendering\nVersion: 2.x development\nABI: %s\nRequested API: OpenGL ES 3.2\nFSR enabled: %d\nFSR preset: %s\nRender scale target: %d%%\nFSR sharpness: %d\nConfig: %s\nLog: %s\n",
        abi,GetFsrEnabled()?1:0,GetFsrPresetName(GetFsrPreset()),
        GetFsrRenderScalePercent(),GetFsrSharpness(),g_path,g_log_path);
    fclose(f);
}

static void OnFsrChanged(int,int value,void*){
    SetFsrEnabled(value!=0);
    SaveConfig();
    WriteSettingDiagnostic("FSR enable toggled");
    logger->Info("[GLES3.2] FSR setting saved. Frame-pipeline integration is still required for visual upscaling.");
}
static void OnPresetChanged(int,int value,void*){
    if(value<0||value>4)return;
    SetFsrPreset((FsrPreset)value);
    SaveConfig();
    WriteSettingDiagnostic("FSR preset changed");
    logger->Info("[GLES3.2] FSR preset=%s scale target=%d%%",
        GetFsrPresetName(GetFsrPreset()),GetFsrRenderScalePercent());
}
static void OnSharpnessChanged(int,int value,void*){
    if(SetFsrSharpness(value)){SaveConfig();WriteSettingDiagnostic("FSR sharpness changed");}
}
static void OnCaptureDiagnostic(int,int value,void*){
    if(value!=1)return;
    WriteStartupDiagnostic();
    WriteSettingDiagnostic("Manual diagnosis capture");
    logger->Info("[Better Rendering] Diagnostic snapshot written: %s",g_log_path[0]?g_log_path:"path unavailable");
}

static void RegisterSettings(){
    if(!g_utils||g_registered)return;
    eTypeOfSettings tab=g_utils->AddSettingsTab("Rendering Setting");
    g_utils->AddClickableItem(tab,"FSR Enable",GetFsrEnabled()?1:0,0,1,kToggle,OnFsrChanged);
    g_utils->AddClickableItem(tab,"FSR Preset",(int)GetFsrPreset(),0,4,kPresets,OnPresetChanged);
    g_utils->AddSliderItem(tab,"FSR Sharpness",GetFsrSharpness(),0,100,OnSharpnessChanged,nullptr);
    eTypeOfSettings diag=g_utils->AddSettingsTab("Diagnosis");
    g_utils->AddClickableItem(diag,"Capture Diagnostic Log",0,0,1,kToggle,OnCaptureDiagnostic);
    g_registered=true;
}

MYMOD(net.drezz.gles32,GLES32,1.2.0,DrezzGG)
BEGIN_DEPLIST()
    ADD_DEPENDENCY_VER(net.rusjj.gtasa.utils,1.6)
END_DEPLIST()

ON_NEW_INTERFACE(){
    if(name&&strcmp(name,"SAUtils")==0){
        g_utils=(ISAUtils*)ptr;
        RegisterSettings();
    }
}
ON_MOD_LOAD(){
    logger->SetTag("GLES3.2");
    SetRenderAPI(RenderAPI::OPENGL_ES_3_2);
    LoadConfig();
    WriteStartupDiagnostic();
    if(!g_utils)g_utils=(ISAUtils*)GetInterface("SAUtils");
    RegisterSettings();
    if(!g_registered)logger->Error("[GLES3.2] SAUtils interface unavailable");
    InstallEGLCreateContextHook();
}
