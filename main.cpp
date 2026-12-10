#include <mod/amlmod.h>
#include <mod/logger.h>
#include <isautils.h>
#include <cstdio>
#include <cstring>
#include "renderer_config.h"
void InstallEGLCreateContextHook();
static ISAUtils* g_utils=nullptr;
static bool g_registered=false;
static char g_log[16]="1";
static char g_path[1024]={0};
static const char* kApi[]={"OpenGL ES 2.0 (Default)","OpenGL ES 3.0","OpenGL ES 3.1","OpenGL ES 3.2","Vulkan (backend unavailable)"};
static const char* kToggle[]={"OFF","ON"};
static const char* kPresets[]={"Performance","Balanced","Quality","Ultra Quality","Native"};

static void SaveConfig(){
 if(!g_path[0])return;
 char tmp[sizeof(g_path)+8];snprintf(tmp,sizeof(tmp),"%s.tmp",g_path);
 FILE*f=fopen(tmp,"w");if(!f){logger->Error("[GLES3.2] Config open failed");return;}
 fprintf(f,"# GLES3.2 settings\n[Rendering]\nAPI=%d\n[FSR]\nEnabled=%d\nPreset=%d\nSharpness=%d\n[Utility]\nLog=%s\n",
 (int)GetRenderAPI(),GetFsrEnabled()?1:0,(int)GetFsrPreset(),GetFsrSharpness(),strcmp(g_log,"0")==0?"0":"1");
 bool ok=fclose(f)==0;if(!ok||rename(tmp,g_path)!=0){remove(tmp);logger->Error("[GLES3.2] Config save failed");return;}
 logger->Info("[GLES3.2] Settings saved");
}
static void LoadConfig(){
 const char*root=aml->GetDataPath();if(!root||!root[0]){logger->Error("[GLES3.2] AML data path unavailable");return;}
 int n=snprintf(g_path,sizeof(g_path),"%s/rendering.ini",root);if(n<=0||(size_t)n>=sizeof(g_path)){g_path[0]=0;return;}
 FILE*f=fopen(g_path,"r");if(!f){SaveConfig();return;}
 char line[128];while(fgets(line,sizeof(line),f)){int v;
  if(sscanf(line,"API=%d",&v)==1){if(v<0||v>4)v=0;SetRenderAPI((RenderAPI)v);}
  else if(sscanf(line,"Enabled=%d",&v)==1)SetFsrEnabled(v!=0);
  else if(sscanf(line,"Preset=%d",&v)==1){if(v<0||v>4)v=2;SetFsrPreset((FsrPreset)v);}
  else if(sscanf(line,"Sharpness=%d",&v)==1){if(v<0)v=0;if(v>100)v=100;SetFsrSharpness(v);}
  else if(strncmp(line,"Log=",4)==0){size_t z=strcspn(line+4,"\r\n");if(z>=sizeof(g_log))z=sizeof(g_log)-1;memcpy(g_log,line+4,z);g_log[z]=0;if(strcmp(g_log,"0")!=0)strcpy(g_log,"1");}
 }
 fclose(f);logger->Info("[GLES3.2] Loaded %s, FSR %s, preset %s",GetRenderAPIName(GetRenderAPI()),GetFsrEnabled()?"ON":"OFF",GetFsrPresetName(GetFsrPreset()));
}
static void OnApiChanged(int,int v,void*){if(v<0||v>4)return;SetRenderAPI((RenderAPI)v);SaveConfig();logger->Info("[GLES3.2] API saved; full restart required.");}
static void OnFsrChanged(int,int v,void*){SetFsrEnabled(v!=0);SaveConfig();logger->Info("[GLES3.2] FSR option saved; live render integration is not active yet.");}
static void OnPresetChanged(int,int v,void*){if(v<0||v>4)return;SetFsrPreset((FsrPreset)v);SaveConfig();logger->Info("[GLES3.2] Preset %s scale target %d%%",GetFsrPresetName(GetFsrPreset()),GetFsrRenderScalePercent());}
static void OnSharpnessChanged(int,int v,void*){if(SetFsrSharpness(v))SaveConfig();}
static void OnRestart(uintptr_t){logger->Info("[GLES3.2] Close GTA completely, then relaunch to apply API changes.");}
static void RegisterSettings(){
 if(!g_utils||g_registered)return;
 eTypeOfSettings tab=g_utils->AddSettingsTab("Rendering API");
 g_utils->AddClickableItem(tab,"Graphics API",(int)GetRenderAPI(),0,4,kApi,OnApiChanged);
 g_utils->AddClickableItem(tab,"FSR Enable (UI/config stage)",GetFsrEnabled()?1:0,0,1,kToggle,OnFsrChanged);
 g_utils->AddClickableItem(tab,"FSR Preset",(int)GetFsrPreset(),0,4,kPresets,OnPresetChanged);
 g_utils->AddClickableItem(tab,"FSR Sharpness",GetFsrSharpness(),0,100,nullptr,OnSharpnessChanged);
 g_utils->AddButton(tab,"Restart Required (close and reopen GTA)",OnRestart);
 g_registered=true;
}
MYMOD(net.drezz.gles32,GLES32,1.1.0,DrezzGG)
BEGIN_DEPLIST()
 ADD_DEPENDENCY_VER(net.rusjj.gtasa.utils,1.6)
END_DEPLIST()
ON_NEW_INTERFACE(){if(name&&strcmp(name,"SAUtils")==0){g_utils=(ISAUtils*)ptr;RegisterSettings();}}
ON_MOD_LOAD(){
 logger->SetTag("GLES3.2");LoadConfig();
 if(!g_utils)g_utils=(ISAUtils*)GetInterface("SAUtils");
 RegisterSettings();if(!g_registered)logger->Error("[GLES3.2] SAUtils interface unavailable");
 InstallEGLCreateContextHook();
}
