#include "spans.h"
#include <stdbool.h>
#include <string.h>

typedef struct { const uint32_t *cp; size_t n; } Text;

/* Fold only for matching. Out-of-range lookahead is never a word character. */
static inline uint32_t at(Text s,size_t i) {
    if (i>=s.n) return 0;
    uint32_t c=s.cp[i];
    if (c>=0xff01 && c<=0xff5e) c-=0xfee0;
    return c>='A' && c<='Z' ? c+32 : c;
}
static bool digit(uint32_t c) { return c>='0' && c<='9'; }
static bool alpha(uint32_t c) { return c>='a' && c<='z'; }
static bool alnum(uint32_t c) { return alpha(c) || digit(c); }
static bool latin(uint32_t c) {
    return alpha(c) || (c>=0xc0 && c<=0x24f && c!=0xd7 && c!=0xf7);
}
static size_t digits(Text s,size_t i) {
    while (digit(at(s,i))) i++;
    return i;
}

static size_t url(Text s,size_t i) {
    if (at(s,i+1)!='t' || at(s,i+2)!='t' || at(s,i+3)!='p') return i;
    size_t j=i+4+(at(s,i+4)=='s');
    if (at(s,j)!=':' || at(s,j+1)!='/' || at(s,j+2)!='/' ||
        !alnum(at(s,j+3))) return i;
    size_t depth=0;
    for (j+=3;j<s.n;j++) {
        uint32_t c=at(s,j);
        if (c=='(') depth++;
        else if (c==')' && depth) depth--;
        else if (!alnum(c) && !(c && c<128 && strchr("-._~:/?#@!$&*+,;=%",c))) break;
    }
    while (strchr(".,;:!?(",at(s,j-1))) j--;
    return j;
}

/* Bounded lookahead also for repeated failed matches such as a+a+a+...
   Accept ordinary mailbox names and require a dot in the domain. */
static size_t email(Text s,size_t i) {
    size_t j=i;
    while (j-i<64) {
        uint32_t c=at(s,j);
        if (!alnum(c) && c!='_' && c!='+' && c!='-' && c!='%' && c!='.') break;
        if (c=='.' && at(s,j+1)=='.') return i;
        j++;
    }
    if (at(s,j)!='@' || at(s,j-1)=='.') return i;
    size_t host=++j;
    for (;;) {
        if (!alnum(at(s,j))) return i;
        size_t label=j++;
        while (alnum(at(s,j)) || at(s,j)=='-') {
            if (j-label>=63 || j-host>=253) return i;
            j++;
        }
        if (at(s,j-1)=='-') return i;
        if (at(s,j)!='.' || !alnum(at(s,j+1))) return label>host ? j : i;
        j++;
    }
}

/* One or two digits. Failed fields consume nothing. */
static size_t field(Text s,size_t i,unsigned min,unsigned max,bool two) {
    if (!digit(at(s,i))) return i;
    size_t j=i+1;
    unsigned v=at(s,i)-'0';
    if (digit(at(s,j))) v=v*10+at(s,j++)-'0';
    if ((two && j-i!=2) || digit(at(s,j)) || v<min || v>max) return i;
    return j;
}
static size_t clock_end(Text s,size_t i) {
    size_t h=field(s,i,0,23,false);
    if (h==i || at(s,h)!=':') return i;
    size_t m=field(s,h+1,0,59,true);
    if (m==h+1) return i;
    if (at(s,m)!=':') return m;
    size_t sec=field(s,m+1,0,59,true);
    return sec==m+1 ? m : sec;
}
static size_t date_end(Text s,size_t i) {
    uint32_t sep=at(s,i+4);
    if (sep!='-' && sep!='/') return i;
    size_t m=field(s,i+5,1,12,false);
    if (m==i+5 || at(s,m)!=sep) return i;
    size_t d=field(s,m+1,1,31,false);
    if (d==m+1) return i;
    if (at(s,d)!='t') return d;
    size_t t=clock_end(s,d+1);
    if (t==d+1) return d;
    if (at(s,t)=='z') return t+1;
    if (at(s,t)=='+' || at(s,t)=='-') {
        size_t zone=clock_end(s,t+1);
        if (zone>t+1) return zone;
    }
    return t;
}

/* Keep quantities distinct from their counters and units (20kg, 2.5cm).
   Japanese powers of ten belong to the value, as in 1億2,500万円. */
static size_t number(Text s,size_t i) {
    size_t j=i;
    for (;;) {
        size_t start=j;
        j=digits(s,j);
        if (j-start<=3) {
            while (at(s,j)==',' && digit(at(s,j+1)) && digit(at(s,j+2)) &&
                   digit(at(s,j+3)) && !digit(at(s,j+4))) j+=4;
        }
        while (at(s,j)=='.' && digit(at(s,j+1))) j=digits(s,j+1);
        uint32_t c=at(s,j);
        if (c==0x5341 || c==0x767e || c==0x5343) c=at(s,++j); /* 十百千 */
        if (c==0x4e07 || c==0x5104 || c==0x5146) j++;         /* 万億兆 */
        if (!digit(at(s,j))) return j;
    }
}

static size_t word(Text s,size_t i) {
    uint32_t c=at(s,i);
    if (c=='h') {
        size_t end=url(s,i);
        if (end!=i) return end;
    }
    size_t j=email(s,i);
    if (j!=i) return j;
    if (digit(c)) {
        j=digits(s,i);
        size_t end=j-i==4 ? date_end(s,i) : j-i<=2 ? clock_end(s,i) : i;
        if (end!=i) return end;
        uint32_t suffix=at(s,j);
        uint32_t raw=j<s.n?s.cp[j]:0;
        if (raw>=0xff01 && raw<=0xff5e) raw-=0xfee0;
        /* Case is significant for 5G (mobile) versus 5g (mass). */
        bool code=j==i+1 && ((c=='0' && suffix=='x') ||
                  ((c=='2' || c=='3') && raw=='D') ||
                  ((c=='4' || c=='5') && raw=='G' && !latin(at(s,j+1))));
        if (!code) return number(s,i);
    } else if ((c=='c' || c=='f') && at(s,i+1)=='#') return digits(s,i+2);
    else if (c=='c' && at(s,i+1)=='+' && at(s,i+2)=='+') return digits(s,i+3);
    /* Dots for versions, underscores for identifiers. A hyphen needs
       a named prefix (Wi-Fi, GPT-4o), never a bare numeric range. */
    bool named=false;
    while (j<s.n) {
        uint32_t x=at(s,j);
        if (latin(x)) named=true;
        else if (!digit(x) && x!='_' && !(x>=0x300 && x<=0x36f)) {
            if (x!='.' && !(x=='-' && named && j-i>1)) break;
            if (!alnum(at(s,j+1))) break;
        }
        j++;
    }
    return j;
}

static size_t social(Text s,size_t i) {
    bool tag=at(s,i)=='#';
    size_t j=i+1;
    for (;j<s.n;j++) {
        uint32_t c=at(s,j);
        if (alnum(c) || c=='_') continue;
        /* Stop before hiragana rather than absorb a following particle. */
        if (tag && ((c>=0x4e00 && c<=0x9fff) || (c>=0x30a1 && c<=0x30fa) ||
                    c==0x30fc)) continue;
        break;
    }
    return j>i+1 ? j : i;
}

static bool flag(uint32_t c) { return c>=0x1f1e6 && c<=0x1f1ff; }
static bool picture(uint32_t c) {
    return (c>=0x1f300 && c<=0x1faff) || (c>=0x2600 && c<=0x27bf);
}
static bool mark(uint32_t c) {
    return (c>=0x300 && c<=0x36f) || c==0x3099 || c==0x309a ||
           (c>=0xfe00 && c<=0xfe0f) || (c>=0xe0100 && c<=0xe01ef) ||
           (c>=0x1f3fb && c<=0x1f3ff);
}
static size_t keycap(Text s,size_t i) {
    uint32_t c=at(s,i);
    if (!digit(c) && c!='#' && c!='*') return i;
    size_t k=i+1+(at(s,i+1)==0xfe0f);
    return at(s,k)==0x20e3 ? k+1 : i;
}
static size_t span(Text s,size_t i) {
    uint32_t c=at(s,i);
    if (flag(c)) return i+1+flag(at(s,i+1));
    if (picture(c)) {
        size_t j=i+1;
        for (;;) {
            while (mark(at(s,j))) j++;
            if (at(s,j)!=0x200d || !picture(at(s,j+1))) return j;
            j+=2;
        }
    }
    size_t k=keycap(s,i);
    if (k!=i) return k;
    if (latin(c) || digit(c) || c=='_') return word(s,i);
    if (c=='#' || c=='@') return social(s,i);
    if (c=='.' && at(s,i+1)=='n' && at(s,i+2)=='e' && at(s,i+3)=='t')
        return word(s,i+1);
    return i;
}

void hy_protect_spans(const uint32_t *cp,size_t n,uint8_t *cut) {
    Text s={cp,n};
    for (size_t i=0;i<n;) {
        /* Han, kana and Japanese punctuation cannot start a protected
           span. Earlier matches may still consume them (e.g. a hashtag). */
        uint32_t x=cp[i];
        if (x>=0x2800 && x<0xfe00 && x-0x3099u>=2) { i++; continue; }
        size_t end=span(s,i);
        if (end==i) {
            if (i && mark(cp[i])) cut[i-1]=HY_LOCKED;
            i++;
            continue;
        }
        /* An identifier, number or URL can consume the base of a
           following keycap. Leave it for the next complete span. */
        if (end>i+1 && end<n && (cp[end]==0xfe0f || cp[end]==0x20e3) &&
            keycap(s,end-1)!=end-1) end--;
        while (end<n && mark(cp[end])) end++;
        if (i) cut[i-1]=1;
        memset(cut+i,HY_LOCKED,end-i-1);
        cut[end-1]=1;
        i=end;
    }
}
