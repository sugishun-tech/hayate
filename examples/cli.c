#include "hayate.h"
#include <stdio.h>
#include <string.h>

int main(int argc,char **argv) {
    const char *text="東京で働いた";
    hy_model *model;
    int err=hy_open("models/refine.bin","models/tags.bin",argc>1 ? argv[1] : NULL,&model);
    if (err) { fprintf(stderr,"%s\n",hy_error(err)); return 1; }
    hy_worker *w=hy_new(model);
    const hy_token *t;
    size_t n;
    err=w ? hy_analyze(w,text,strlen(text),&t,&n) : HY_NOMEM;
    if (!err) for (size_t i=0;i<n;i++) {
        hy_features f;
        err=hy_get(model,t[i].id,&f);
        if (err) break;
        fwrite(text+t[i].start,1,t[i].end-t[i].start,stdout);
        printf("\t%s\t%s\n",f.pos,f.reading);
    }
    hy_free(w);
    hy_close(model);
    if (err) fprintf(stderr,"%s\n",hy_error(err));
    return err!=HY_OK;
}
