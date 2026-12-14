// SPDX-License-Identifier: AGPL-3.0-or-later
// Supply two distinct empty temporary directories. Link with olaf_db, mdb and midl.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "olaf_db.h"

int main(int argc,char **argv){
    assert(argc==3 && strcmp(argv[1],argv[2]));
    Olaf_DB *w=olaf_db_new(argv[1],false);
    struct Olaf_DB_Hit out[5];
    assert(olaf_db_range(w,0,UINT64_MAX,out,5)==0);
    assert(olaf_db_profile(w,"robust.1",false));
    assert(!olaf_db_profile(w,"classic",true));
    uint64_t keys[]={0,9,9,10,UINT64_MAX},values[]={0,18,17,0,UINT64_MAX};
    olaf_db_store(w,keys,values,5);
    olaf_db_destroy(w);
    Olaf_DB *r=olaf_db_new(argv[1],true);
    assert(olaf_db_profile(r,"robust.1",false));
    assert(!olaf_db_profile(r,"robust.2",false));
    assert(olaf_db_range(r,0,UINT64_MAX,out,5)==5);
    assert(out[0].key==0 && out[0].value==0);
    assert(out[1].key==9 && out[1].value==17);
    assert(out[2].key==9 && out[2].value==18);
    assert(out[3].key==10 && out[3].value==0);
    assert(out[4].key==UINT64_MAX && out[4].value==UINT64_MAX);
    assert(olaf_db_range(r,9,9,out,1)==2);
    assert(olaf_db_range(r,9,9,NULL,0)==1);
    assert(olaf_db_range(r,10,9,out,5)==0);
    assert(olaf_db_range(r,1,8,out,5)==0);
    assert(olaf_db_range(r,UINT64_MAX,UINT64_MAX,out,1)==1);
    w=olaf_db_new(argv[1],false);
    assert(!olaf_db_profile(w,"gabor",false));
    olaf_db_destroy(w);
    olaf_db_destroy(r);

    w=olaf_db_new(argv[2],false);
    olaf_db_store(w,keys,values,1);
    olaf_db_destroy(w);
    r=olaf_db_new(argv[2],true);
    assert(olaf_db_profile(r,"classic",true));
    assert(!olaf_db_profile(r,"robust",false));
    assert(!olaf_db_range(r,1,UINT64_MAX,out,5));
    w=olaf_db_new(argv[2],false);
    assert(!olaf_db_profile(w,"robust",false));
    assert(olaf_db_profile(w,"classic",true));
    olaf_db_destroy(w);
    olaf_db_destroy(r);
    char cache[4096];
    int len=snprintf(cache,sizeof(cache),"%s/sample.tdb",argv[1]);
    assert(len>0 && (size_t)len<sizeof(cache));
    const char *invalid[]={
        "fp_hash, t1\n20, 1\n21, 4294967296\n",
        "fp_hash, t1\n20, 1\n21, 4",
        "fp_hash, t1\n20, 1\n",
        "fp_hash, t1\n20, 1\n21, 2\n22, 3\n",
        "fp_hash, t1\n20, 1\n-1, 0\n",
        "fp_hash, t1\n20, 1\n18446744073709551616, 0\n",
        "bad header\n20, 1\n21, 0\n",
    };
    for(size_t i=0;i<sizeof(invalid)/sizeof(*invalid);i++){
        FILE *fp=fopen(cache,"wb");
        assert(fp && fputs(invalid[i],fp)>=0 && fclose(fp)==0);
        w=olaf_db_new(argv[1],false);
        assert(!olaf_db_import(w,cache,78,2));
        olaf_db_abort(w);
        r=olaf_db_new(argv[1],true);
        assert(olaf_db_range(r,20,22,out,5)==0);
        olaf_db_destroy(r);
    }
    FILE *fp=fopen(cache,"wb");
    assert(fp && fputs("fp_hash, t1\r\n20, 4294967295\r\n",fp)>=0 && fclose(fp)==0);
    w=olaf_db_new(argv[1],false);
    assert(olaf_db_import(w,cache,78,1));
    fp=fopen(cache,"wb");
    assert(fp && fputs("fp_hash, t1, f1, m1, t2, f2, m2, t3, f3, m3\n"
        "21, 0, 0, 1.25, 4, 17, 0.9, 8, 21, 1.35\n",fp)>=0 && fclose(fp)==0);
    assert(olaf_db_import(w,cache,79,1));
    olaf_db_destroy(w);
    r=olaf_db_new(argv[1],true);
    assert(olaf_db_range(r,20,22,out,5)==2);
    assert(out[0].value==(UINT64_C(0xffffffff00000000)|78) && out[1].value==79);
    olaf_db_destroy(r);
    puts("Profile, range and import tests passed");
}
