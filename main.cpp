#include <mod/amlmod.h>
#include <mod/logger.h>
#include <isautils.h>
#include <cstdio>
#include <cstring>
#include "renderer_config.h"
void InstallEGLCreateContextHook();
void ConfigureRenderingLog(const char*,const char*);
static ISAUtils* g_utils=nullptr; static bool g_registered=false;
static char g_log[16]="1"; static char g_path[1024]={0};
static const char* kApi[]={"OpenGL ES 2.0 (Default)","OpenGL ES 3.0","OpenGL ES 3.1","OpenGL ES 3.2","Vulkan 1.0 (Backend unavailable)"};
static const char* kRestart[]={"Restart Required"};
static void SaveConfig(){if(!g_path[0])return;FILE*f=fopen(g_path,"w");if(!f){logger->Error("[Better Rendering] Config write failed");return;}fprintf(f,"[Rendering]\nAPI=%d\n\n[Utility]\nLog=%s\n",(int)GetRenderAPI(),g_log);fclose(f);}
static void LoadConfig(){const char*r=aml->GetDataPath();if(!r||!r[0])return;snprintf(g_path,sizeof(g_path),"%s/rendering.ini",r);FILE*f=fopen(g_path,"r");if(f){char line[128];while(fgets(line,sizeof(line),f)){int v;if(sscanf(line,"API=%d",&v)==1){if(v<0||v>4)v=0;SetRenderAPI((RenderAPI)v);}else if(!strncmp(line,"Log=",4)){size_t n=strcspn(line+4,"\r\n");if(n>=sizeof(g_log))n=sizeof(g_log)-1;memcpy(g_log,line+4,n);g_log[n]=0;}}fclose(f);}ConfigureRenderingLog(r,g_log);if(!f)SaveConfig();logger->Info("[Better Rendering] Selected API: %s",GetRenderAPIName(GetRenderAPI()));}
static void OnApi(int,int v,void*){if(v<0||v>4)return;SetRenderAPI((RenderAPI)v);SaveConfig();logger->Info("[Better Rendering] Saved %s; restart game to apply.",GetRenderAPIName(GetRenderAPI()));}
static void RegisterSettings(){if(!g_utils||g_registered)return;eTypeOfSettings t=g_utils->AddSettingsTab("Rendering API");g_utils->AddClickableItem(t,"Graphics API",(int)GetRenderAPI(),0,4,kApi,OnApi,nullptr);g_utils->AddClickableItem(t,"Restart Requirment",0,0,0,kRestart,nullptr,nullptr);g_registered=true;}
MYMOD(net.drezz.betterrenderingapi,BetterRenderingApi,1.0.0,DrezzGG)
BEGIN_DEPLIST()
 ADD_DEPENDENCY_VER(net.rusjj.gtasa.utils,1.6)
END_DEPLIST()
ON_NEW_INTERFACE(){if(name&&strcmp(name,"SAUtils")==0){g_utils=(ISAUtils*)ptr;RegisterSettings();}}
ON_MOD_LOAD(){logger->SetTag("Better Rendering");LoadConfig();if(!g_utils)g_utils=(ISAUtils*)GetInterface("SAUtils");RegisterSettings();if(!g_registered)logger->Error("[Better Rendering] SAUtils interface unavailable");InstallEGLCreateContextHook();}
