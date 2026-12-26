#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <screen/screen.h>
int main(){
 int types[3]={SCREEN_APPLICATION_CONTEXT,SCREEN_WINDOW_MANAGER_CONTEXT,SCREEN_DISPLAY_MANAGER_CONTEXT};
 const char* names[3]={"APP","WM","DM"};
 for(int t=0;t<3;t++){
  screen_context_t c=NULL; int rc=screen_create_context(&c,types[t]); if(rc) continue;
  printf("ctx %s\n",names[t]);
  const int props[2]={SCREEN_PROPERTY_FOCUS,SCREEN_PROPERTY_MTOUCH_FOCUS};
  const char* pn[2]={"focus","mtouch_focus"};
  for(int i=0;i<2;i++){ void* w=NULL; errno=0; rc=screen_get_context_property_pv(c,props[i],&w); printf(" %s rc=%d errno=%d ptr=%p\n",pn[i],rc,errno,w); if(rc==0&&w){ int owner=-1,pos[2]={0},sz[2]={0},vis=-1,z=0,sens=-1; char grp[128]="",id[64]="",cls[64]=""; screen_window_t win=(screen_window_t)w; screen_get_window_property_iv(win,SCREEN_PROPERTY_OWNER_PID,&owner); screen_get_window_property_iv(win,SCREEN_PROPERTY_POSITION,pos); screen_get_window_property_iv(win,SCREEN_PROPERTY_SIZE,sz); screen_get_window_property_iv(win,SCREEN_PROPERTY_VISIBLE,&vis); screen_get_window_property_iv(win,SCREEN_PROPERTY_ZORDER,&z); screen_get_window_property_iv(win,SCREEN_PROPERTY_SENSITIVITY,&sens); screen_get_window_property_cv(win,SCREEN_PROPERTY_GROUP,sizeof grp,grp); screen_get_window_property_cv(win,SCREEN_PROPERTY_ID_STRING,sizeof id,id); screen_get_window_property_cv(win,SCREEN_PROPERTY_CLASS,sizeof cls,cls); printf("   owner=%d pos=%d,%d size=%dx%d vis=%d z=%d sens=%d grp='%s' id='%s' cls='%s'\n",owner,pos[0],pos[1],sz[0],sz[1],vis,z,sens,grp,id,cls); } }
  screen_destroy_context(c);
 }
 return 0;
}
