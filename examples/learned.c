#include "hayate.h"
#include <stdio.h>
#include <string.h>

int main(void) {
    hy_model *m=NULL;
    const char text[]="東京で働いた。";
    char out[2*sizeof(text)];
    size_t n=0;
    int r=hy_open_learned(NULL,"models/refine.bin",NULL,NULL,&m);
    hy_worker *w=NULL;
    if (!r && !(w=hy_new(m))) r=HY_NOMEM;
    if (!r) r=hy_wakati(w,text,strlen(text),HY_REFINE_SEG,out,sizeof out,&n);
    if (!r) {
        if (fwrite(out,1,n,stdout)!=n || putchar('\n')==EOF) r=HY_IO;
    }
    if (r) fprintf(stderr,"%s\n",hy_error(r));
    hy_free(w);
    hy_close(m);
    return !!r;
}
