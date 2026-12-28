/* White-box differential test. Use the ordinary dictionary and decision
   tree, bypassing the short-word table, leaf masks and block traversal. */
#include "../tags/tags.c"
#include <assert.h>
#include <stdio.h>

static uint32_t random32(void) {
    static uint32_t state=1234567;
    state^=state<<13;
    state^=state>>17;
    state^=state<<5;
    return state;
}

static void check(const ht_model *m,size_t n) {
    enum { LIMIT=193 };
    hy_token result[LIMIT];
    uint32_t base[LIMIT+4]={0};
    char *s=malloc(n*64+1);
    assert(s && n<=LIMIT);
    size_t size=0;
    for (size_t i=0;i<n;i++) {
        uint32_t k=random32(),id=3+k%(m->h->first_cold-3);
        if (i%3) id=3+k%(HOT_WORDS-3);
        const char *word=m->pool+m->entry[id].surface;
        size_t len=strnlen(word,60);
        if (k%11==0) { word="は\0"; len=4; }
        if (k%17==0) { word="１２３４５６"; len=strlen(word); }
        if (k%29==0) { word="7"; len=1; }
        if (i%13==0) s[size++]=' ';
        memcpy(s+size,word,len);
        result[i]=(hy_token){(uint32_t)size,(uint32_t)(size+len),0};
        base[i+2]=lookup(m,(const unsigned char *)word,len);
        size+=len;
    }
    s=realloc(s,size?size:1);
    assert(s);
    assert(ht_tag(m,s,result,n)==HY_OK);
    uint32_t prev=0;
    for (size_t i=0;i<n;i++) {
        uint32_t id=base[i+2];
        if (id<m->h->first_cold && m->entry[id].tree)
            id=ordinary(m,id,prev,base[i+1],base[i+3],base[i],base[i+4]);
        assert(result[i].id==id);
        prev=id;
    }
    free(s);
}

int main(void) {
    ht_model *m=ht_load("models/tags.bin");
    assert(m && m->h->first_cold>=HOT_WORDS);
    unsigned trees=0;
    for (size_t i=0;i<HOT_WORDS;i++) trees+=m->decisions[i]!=NULL;
    assert(trees);
    for (size_t n=0;n<=193;n++)
        for (int r=0;r<8;r++) check(m,n);
    ht_destroy(m);
    printf("tag lookup and context parity OK, %u compiled trees\n",trees);
    return 0;
}
