/* Independent fixture reader using Apple's actual packed disk structures.
 * This checks the formatter's output; it is NOT fsck or a kernel mount test. */
#include <assert.h>
#include <endian.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
typedef char uuid_string_t[37]; /* Darwin UUID text ABI, absent from Linux uuid.h. */
#include "hfs_format.h"
_Static_assert(sizeof(HFSPlusVolumeHeader) == 512, "volume ABI");
_Static_assert(sizeof(HFSPlusForkData) == 80, "fork ABI");
_Static_assert(sizeof(HFSPlusCatalogFolder) == 88, "folder ABI");
_Static_assert(sizeof(HFSPlusCatalogFile) == 248, "file ABI");
_Static_assert(sizeof(BTHeaderRec) == 106, "B-tree ABI");
static uint16_t u16(const void *p) { uint16_t v; memcpy(&v,p,2); return be16toh(v); }
static uint32_t u32(const void *p) { uint32_t v; memcpy(&v,p,4); return be32toh(v); }
static uint64_t u64(const void *p) { uint64_t v; memcpy(&v,p,8); return be64toh(v); }
static int fd;
static void readat(void *p, size_t n, uint64_t at) { assert(pread(fd,p,n,at)==(ssize_t)n); }
static uint64_t start(const HFSPlusForkData *f) { return (uint64_t)u32(&f->extents[0].startBlock)*4096; }
static void name(const void *vp, char *out, size_t len) {
 const unsigned char *p=vp; unsigned count=u16(p); assert(count<len);
 for (unsigned i=0;i<count;i++) { unsigned c=u16(p+2+i*2); assert(c && c<128); out[i]=c; }
 out[count]=0;
}
static void tree(const HFSPlusForkData *fork, int record_count, int maxkey, int compare,
                 unsigned char *leaf, size_t nodesize, unsigned mib, unsigned clump_mib) {
 unsigned char h[8192]; assert(nodesize<=sizeof h); readat(h,nodesize,start(fork));
 BTNodeDescriptor *nd=(void *)h; BTHeaderRec *bt=(void *)(h+sizeof *nd);
 assert(nd->kind==kBTHeaderNode && u16(&nd->numRecords)==3);
 assert(u16(&bt->nodeSize)==nodesize && u16(&bt->maxKeyLength)==maxkey);
 unsigned nodes=mib ? mib*1024*1024/nodesize : 16;
 unsigned clump=clump_mib ? clump_mib*1024*1024 : nodes*nodesize;
 assert(u64(&fork->logicalSize)==(uint64_t)nodes*nodesize);
 assert(u32(&fork->clumpSize)==clump && u32(&bt->clumpSize)==clump);
 assert(nodes<=(nodesize-256)*8 && !u32(&nd->fLink));
 assert(u32(&bt->totalNodes)==nodes && u32(&bt->freeNodes)==nodes-(record_count?2:1));
 for (size_t i=249;i<nodesize-8;i++) assert(h[i]==0);
 assert(u32(&bt->leafRecords)==(unsigned)record_count && bt->keyCompareType==compare);
 assert(u16(h+nodesize-2)==14 && u16(h+nodesize-4)==120 && u16(h+nodesize-6)==248);
 assert(h[248]==(record_count?0xc0:0x80));
 if (!record_count) { assert(!u32(&bt->rootNode)); return; }
 assert(u16(&bt->treeDepth)==1 && u32(&bt->rootNode)==1);
 assert(u32(&bt->firstLeafNode)==1 && u32(&bt->lastLeafNode)==1);
 readat(leaf,nodesize,start(fork)+nodesize); nd=(void *)leaf;
 assert(nd->kind==kBTLeafNode && nd->height==1 && u16(&nd->numRecords)==record_count);
 unsigned previous=14;
 for (int i=0;i<=record_count;i++) {
  unsigned off=u16(leaf+nodesize-2*(i+1));
  assert(off>=previous && off<nodesize-2*(record_count+1)); previous=off;
 }
}
int main(int argc, char **argv) {
 int reformatted=argc==3 && !strcmp(argv[2],"--reformatted");
 int fixture=argc==3 && !strcmp(argv[2],"--fixture");
 assert(argc==2 || fixture || reformatted);
 fd=open(argv[1],O_RDONLY); assert(fd>=0);
 struct stat st; assert(!fstat(fd,&st)); assert(S_ISREG(st.st_mode));
 HFSPlusVolumeHeader vh,backup; readat(&vh,sizeof vh,1024); readat(&backup,sizeof backup,st.st_size-1024);
 assert(!memcmp(&vh,&backup,sizeof vh));
 assert(u16(&vh.signature)==kHFSXSigWord && u16(&vh.version)==kHFSXVersion);
 assert(u32(&vh.attributes)==(kHFSVolumeUnmountedMask |
        (reformatted ? kHFSUnusedNodeFixMask : 0)) && !u32(&vh.journalInfoBlock));
 assert(u32(&vh.blockSize)==4096 && (uint64_t)u32(&vh.totalBlocks)*4096==(uint64_t)st.st_size);
 assert(u32(&vh.fileCount)==(fixture?2:0) && u32(&vh.folderCount)==(fixture?1:0) &&
        u32(&vh.nextCatalogID)==(fixture?19:16));
 unsigned total=u32(&vh.totalBlocks), nbytes=(total+7)/8, used=0;
 unsigned char *bits=malloc(nbytes); assert(bits); readat(bits,nbytes,start(&vh.allocationFile));
 for (unsigned i=0;i<total;i++) used+=!!(bits[i/8]&(0x80>>(i%8)));
 assert(used+u32(&vh.freeBlocks)==total && (bits[0]&0x80));
 unsigned end=1;
 const HFSPlusForkData *forks[]={&vh.allocationFile,&vh.extentsFile,&vh.catalogFile,&vh.attributesFile};
 for (unsigned f=0;f<4;f++) {
  unsigned b=u32(&forks[f]->extents[0].startBlock), n=u32(&forks[f]->totalBlocks);
  assert(b==end && n==u32(&forks[f]->extents[0].blockCount)); end=b+n;
  assert(u64(&forks[f]->logicalSize)<=(uint64_t)n*4096);
  for (unsigned i=b;i<end;i++) assert(bits[i/8]&(0x80>>(i%8)));
 }
 int large=total>=16u*1024*256;
 unsigned char leaf[8192]; tree(&vh.extentsFile,0,10,0,leaf,4096,large?8:0,large?5:0);
 tree(&vh.catalogFile,fixture?8:2,516,kHFSBinaryCompare,leaf,8192,large?64:0,large?32:0);
 const char *expected_names[]={"HakiOSData","","hello.txt","test","","","persist.txt",""};
 unsigned parents[]={1,2,2,2,16,17,17,18}; unsigned files=0, folders=0, threads=0;
 for (unsigned i=0;i<(fixture?8u:2u);i++) {
  unsigned off=u16(leaf+8192-2*(i+1)), next=u16(leaf+8192-2*(i+2));
  unsigned char *key=leaf+off; unsigned keylen=u16(key); char filename[256];
  assert(keylen>=6 && off+keylen+4<=next); assert(u32(key+2)==parents[i]);
  name(key+6,filename,sizeof filename); assert(!strcmp(filename,expected_names[i]));
  void *data=key+2+keylen; unsigned kind=u16(data);
  if (kind==kHFSPlusFileRecord) {
   HFSPlusCatalogFile *f=data; assert(next-off-keylen-2==sizeof *f);
   assert(u16(&f->bsdInfo.fileMode)==(S_IFREG|0644));
   assert(u16(&f->flags)==(files?2:6));
   assert(u32(&f->bsdInfo.ownerID)==501 && u32(&f->bsdInfo.groupID)==501);
   unsigned b=u32(&f->dataFork.extents[0].startBlock); assert(b==end+files);
   assert(u32(&f->dataFork.totalBlocks)==1 && (bits[b/8]&(0x80>>(b%8))));
   const char *text=files?"userdata_gsi persistence fixture\n":"HakiOS HFS+ read-only mount test\n";
   char content[80]={0}; assert(u64(&f->dataFork.logicalSize)==strlen(text));
   readat(content,strlen(text),start(&f->dataFork)); assert(!strcmp(content,text)); files++;
  } else if (kind==kHFSPlusFolderRecord) {
   HFSPlusCatalogFolder *f=data; assert(next-off-keylen-2==sizeof *f);
   assert(u16(&f->bsdInfo.fileMode)==(S_IFDIR|0755));
   assert((u16(&f->flags)&kHFSHasFolderCountMask) && u32(&f->folderCount)==(fixture && !folders));
   assert(u32(&f->folderID)==(folders?17:2) && u32(&f->valence)==(fixture?(folders?1:2):0)); folders++;
  } else { assert(kind==kHFSPlusFolderThreadRecord || kind==kHFSPlusFileThreadRecord); threads++; }
 }
 assert(files==(fixture?2:0) && folders==(fixture?2:1) && threads==(fixture?4:1));
 assert(used==end+(fixture?3:1));
 assert(bits[(total-1)/8]&(0x80>>((total-1)%8)));
 tree(&vh.attributesFile,fixture?1:0,266,kHFSBinaryCompare,leaf,8192,large?84:0,large?64:0);
 if (fixture) {
 unsigned off=u16(leaf+8190); unsigned char *akey=leaf+off; char attrname[256];
 assert(u32(akey+4)==16 && u32(akey+8)==0); name(akey+12,attrname,sizeof attrname);
 assert(!strcmp(attrname,"com.hakios.test"));
 unsigned char *adata=akey+2+u16(akey); assert(u32(adata)==kHFSPlusAttrInlineData && u32(adata+12)==10);
 assert(!memcmp(adata+16,"hfs-step-6",10));
 }
 free(bits); close(fd); puts("HFS+ volume header, bitmap, B-trees and catalog OK");
}
