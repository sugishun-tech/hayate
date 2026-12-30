#include "hayate.h"
#include <stdio.h>
#include <string.h>

int main(void) {
    hy_model *m=NULL;
    const char text[]="すもももももももものうち";
    char out[2*sizeof(text)];
    size_t n=0;
    int r=hy_open("models/refine.bin","models/tags.bin",NULL,&m);
    hy_worker *w=NULL;
    if (!r && !(w=hy_new(m))) r=HY_NOMEM;
    if (!r) r=hy_wakati(w,text,strlen(text),out,sizeof out,&n);
    if (!r) {
        if (fwrite(out,1,n,stdout)!=n || putchar('\n')==EOF) r=HY_IO;
    }
    if (r) fprintf(stderr,"%s\n",hy_error(r));
    hy_free(w);
    hy_close(m);
    return !!r;
}
