#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <screen/screen.h>
static void dump_group(screen_group_t g, int idx) {
  int wc=-1; int rc=screen_get_group_property_iv(g, SCREEN_PROPERTY_WINDOW_COUNT, &wc);
  printf(" group %d wc=%d rc=%d errno=%d\n", idx, wc, rc, errno);
  if (rc||wc<=0) return;
  screen_window_t* ws=calloc(wc,sizeof(*ws));
  if (screen_get_group_property_pv(g, SCREEN_PROPERTY_WINDOWS, (void**)ws)==0) {
    for (int i=0;i<wc;i++) {
      int owner=-1,pos[2]={0},sz[2]={0},vis=-1,z=0,sens=-1; char grp[128]="",id[64]="",cls[64]="";
      screen_get_window_property_iv(ws[i],SCREEN_PROPERTY_OWNER_PID,&owner);
      screen_get_window_property_iv(ws[i],SCREEN_PROPERTY_POSITION,pos);
      screen_get_window_property_iv(ws[i],SCREEN_PROPERTY_SIZE,sz);
      screen_get_window_property_iv(ws[i],SCREEN_PROPERTY_VISIBLE,&vis);
      screen_get_window_property_iv(ws[i],SCREEN_PROPERTY_ZORDER,&z);
      screen_get_window_property_iv(ws[i],SCREEN_PROPERTY_SENSITIVITY,&sens);
      screen_get_window_property_cv(ws[i],SCREEN_PROPERTY_GROUP,sizeof grp,grp);
      screen_get_window_property_cv(ws[i],SCREEN_PROPERTY_ID_STRING,sizeof id,id);
      screen_get_window_property_cv(ws[i],SCREEN_PROPERTY_CLASS,sizeof cls,cls);
      printf("  win %d owner=%d pos=%d,%d size=%dx%d vis=%d z=%d sens=%d grp='%s' id='%s' cls='%s'\n",i,owner,pos[0],pos[1],sz[0],sz[1],vis,z,sens,grp,id,cls);
    }
  }
  free(ws);
}
int main(){
 int types[3]={SCREEN_APPLICATION_CONTEXT,SCREEN_WINDOW_MANAGER_CONTEXT,SCREEN_DISPLAY_MANAGER_CONTEXT};
 const char* names[3]={"APP","WM","DM"};
 for(int t=0;t<3;t++){
  errno=0; screen_context_t c=NULL; int rc=screen_create_context(&c,types[t]);
  printf("ctx %s rc=%d errno=%d\n",names[t],rc,errno); if(rc) continue;
  int dc=-1; rc=screen_get_context_property_iv(c,SCREEN_PROPERTY_DISPLAY_COUNT,&dc); printf(" dispcount=%d rc=%d errno=%d\n",dc,rc,errno);
  int gc=-1; rc=screen_get_context_property_iv(c,SCREEN_PROPERTY_GROUP_COUNT,&gc); printf(" ctx groups=%d rc=%d errno=%d\n",gc,rc,errno);
  int wc=-1; rc=screen_get_context_property_iv(c,SCREEN_PROPERTY_WINDOW_COUNT,&wc); printf(" ctx windows=%d rc=%d errno=%d\n",wc,rc,errno);
  if(rc==0 && wc>0){ screen_window_t* ws=calloc(wc,sizeof(*ws)); if(screen_get_context_property_pv(c,SCREEN_PROPERTY_WINDOWS,(void**)ws)==0){ for(int i=0;i<wc;i++){ int owner=-1,pos[2]={0},sz[2]={0},vis=-1,z=0,sens=-1; char grp[128]="",id[64]="",cls[64]=""; screen_get_window_property_iv(ws[i],SCREEN_PROPERTY_OWNER_PID,&owner); screen_get_window_property_iv(ws[i],SCREEN_PROPERTY_POSITION,pos); screen_get_window_property_iv(ws[i],SCREEN_PROPERTY_SIZE,sz); screen_get_window_property_iv(ws[i],SCREEN_PROPERTY_VISIBLE,&vis); screen_get_window_property_iv(ws[i],SCREEN_PROPERTY_ZORDER,&z); screen_get_window_property_iv(ws[i],SCREEN_PROPERTY_SENSITIVITY,&sens); screen_get_window_property_cv(ws[i],SCREEN_PROPERTY_GROUP,sizeof grp,grp); screen_get_window_property_cv(ws[i],SCREEN_PROPERTY_ID_STRING,sizeof id,id); screen_get_window_property_cv(ws[i],SCREEN_PROPERTY_CLASS,sizeof cls,cls); printf("  cwin %d owner=%d pos=%d,%d size=%dx%d vis=%d z=%d sens=%d grp='%s' id='%s' cls='%s'\n",i,owner,pos[0],pos[1],sz[0],sz[1],vis,z,sens,grp,id,cls);} } free(ws); }
  if(gc>0){ screen_group_t* gs=calloc(gc,sizeof(*gs)); if(screen_get_context_property_pv(c,SCREEN_PROPERTY_GROUPS,(void**)gs)==0){ for(int i=0;i<gc;i++) dump_group(gs[i],i);} free(gs); }
  if(dc>0){ screen_display_t* ds=calloc(dc,sizeof(*ds)); if(screen_get_context_property_pv(c,SCREEN_PROPERTY_DISPLAYS,(void**)ds)==0){ for(int d=0;d<dc;d++){ int dgc=-1; rc=screen_get_display_property_iv(ds[d],SCREEN_PROPERTY_GROUP_COUNT,&dgc); printf(" display %d groups=%d rc=%d errno=%d\n",d,dgc,rc,errno); if(rc==0&&dgc>0){ screen_group_t* gs=calloc(dgc,sizeof(*gs)); if(screen_get_display_property_pv(ds[d],SCREEN_PROPERTY_GROUPS,(void**)gs)==0){ for(int i=0;i<dgc;i++) dump_group(gs[i],i);} free(gs);} } } free(ds); }
  screen_destroy_context(c);
 }
 return 0;
}
