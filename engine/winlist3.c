#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <screen/screen.h>
static void pwin(screen_window_t win,const char* tag){
 int owner=-1,pos[2]={0},sz[2]={0},vis=-1,z=0,sens=-1,vis2=-1; char grp[128]="",id[64]="",cls[64]=""; errno=0; int r;
 #define P(prop,var) do{errno=0; r=screen_get_window_property_iv(win,prop,&var); printf("   %s.%s rc=%d e=%d v=%d\n",tag,#prop,r,errno,var);}while(0)
 P(SCREEN_PROPERTY_OWNER_PID,owner); P(SCREEN_PROPERTY_POSITION,vis2);
 errno=0; r=screen_get_window_property_iv(win,SCREEN_PROPERTY_POSITION,pos);
 printf(" %s owner=%d pos=%d,%d rc=%d\n",tag,owner,pos[0],pos[1],r);
 errno=0; r=screen_get_window_property_iv(win,SCREEN_PROPERTY_SIZE,sz); printf("  size=%dx%d rc=%d e=%d\n",sz[0],sz[1],r,errno);
 errno=0; r=screen_get_window_property_iv(win,SCREEN_PROPERTY_VISIBLE,&vis); printf("  vis=%d rc=%d e=%d\n",vis,r,errno);
 errno=0; r=screen_get_window_property_iv(win,SCREEN_PROPERTY_ZORDER,&z); printf("  z=%d rc=%d e=%d\n",z,r,errno);
 errno=0; r=screen_get_window_property_iv(win,SCREEN_PROPERTY_SENSITIVITY,&sens); printf("  sens=%d rc=%d e=%d\n",sens,r,errno);
 errno=0; r=screen_get_window_property_cv(win,SCREEN_PROPERTY_GROUP,sizeof grp,grp); printf("  grp='%s' rc=%d e=%d\n",grp,r,errno);
 errno=0; r=screen_get_window_property_cv(win,SCREEN_PROPERTY_ID_STRING,sizeof id,id); printf("  id='%s' rc=%d e=%d\n",id,r,errno);
 errno=0; r=screen_get_window_property_cv(win,SCREEN_PROPERTY_CLASS,sizeof cls,cls); printf("  cls='%s' rc=%d e=%d\n",cls,r,errno);
}
int main(){
 screen_context_t c=NULL; int rc=screen_create_context(&c,SCREEN_WINDOW_MANAGER_CONTEXT); printf("ctx rc=%d e=%d\n",rc,errno);
 void* w=NULL; errno=0; rc=screen_get_context_property_pv(c,SCREEN_PROPERTY_FOCUS,&w); printf("focus rc=%d e=%d ptr=%p\n",rc,errno,w);
 if(rc==0&&w){ screen_window_t fw=(screen_window_t)w; pwin(fw,"focus");
   screen_group_t g=NULL; errno=0; rc=screen_get_window_property_pv(fw,SCREEN_PROPERTY_GROUP,(void**)&g); printf("group rc=%d e=%d ptr=%p\n",rc,errno,g);
   if(rc==0&&g){ int wc=-1; errno=0; rc=screen_get_group_property_iv(g,SCREEN_PROPERTY_WINDOW_COUNT,&wc); printf("group wc=%d rc=%d e=%d\n",wc,rc,errno); if(rc==0&&wc>0){ screen_window_t* ws=calloc(wc,sizeof(*ws)); errno=0; rc=screen_get_group_property_pv(g,SCREEN_PROPERTY_WINDOWS,(void**)ws); printf("get wins rc=%d e=%d\n",rc,errno); if(rc==0){ for(int i=0;i<wc;i++){ char t[32]; snprintf(t,sizeof t,"g%d",i); pwin(ws[i],t);} } free(ws); } }
 }
 screen_destroy_context(c); return 0;
}
