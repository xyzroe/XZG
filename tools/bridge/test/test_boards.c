#include "legacy_import.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
static char *slurp(const char *p){FILE*f=fopen(p,"rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);char*b=malloc(n+1);assert(fread(b,1,n,f)==(size_t)n);b[n]=0;fclose(f);return b;}
static cJSON *mk(const char *name, const char *board_json_name_unused){(void)board_json_name_unused;
  char t[512];snprintf(t,sizeof t,"{\"name\":\"%s\",\"vendor\":\"\",\"logo\":\"\",\"css\":\"\",\"status\":3,\"eth\":{\"phy\":\"LAN8720\",\"addr\":0,\"pwr\":12,\"mdc\":23,\"mdio\":18,\"clk\":\"17_OUT\"},\"uart1\":{\"tx\":4,\"rx\":36,\"rst\":16,\"bsl\":32},\"misc\":{\"btn\":34}}",name);return cJSON_Parse(t);}
int main(void){
  char *txt=slurp("../../../websrc/boards/boards.json");cJSON *root=cJSON_Parse(txt);assert(root);
  // known name -> status 4, vendor from boards.json
  cJSON *h=mk("Olizig",0);cJSON *c=legacy_hw_resolve(h,root);assert(!c);
  assert(cJSON_GetObjectItem(h,"status")->valueint==4);assert(!strcmp(cJSON_GetObjectItem(h,"vendor")->valuestring,"Zig-Star"));cJSON_Delete(h);
  // Multi_12: same pins as Olizig -> candidates incl. Olizig, name replaced, never stays Multi_*
  h=mk("Multi_12",0);c=legacy_hw_resolve(h,root);assert(c&&cJSON_GetArraySize(c)>=1);
  const char *nm=cJSON_GetObjectItem(h,"name")->valuestring;assert(strncmp(nm,"Multi",5));
  int st=cJSON_GetObjectItem(h,"status")->valueint;assert(st==(cJSON_GetArraySize(c)==1?1:2));
  int has=0;cJSON *e;cJSON_ArrayForEach(e,c)if(!strcmp(e->valuestring,"Olizig"))has=1;assert(has);
  printf("Multi_12 -> %d cand, first %s, status %d\n",cJSON_GetArraySize(c),nm,st);cJSON_Delete(c);cJSON_Delete(h);
  // pins no board has -> unchanged (3), no candidates
  h=mk("Weird",0);cJSON_ReplaceItemInObject(cJSON_GetObjectItem(h,"uart1"),"tx",cJSON_CreateNumber(1));
  c=legacy_hw_resolve(h,root);assert(!c&&cJSON_GetObjectItem(h,"status")->valueint==3&&!strcmp(cJSON_GetObjectItem(h,"name")->valuestring,"Weird"));cJSON_Delete(h);
  cJSON_Delete(root);free(txt);puts("boards resolve OK");return 0;}
