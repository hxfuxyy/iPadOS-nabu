/* Device-side acceptance probe. Use --writable /private/var on the init
 * data mount, or a fixture device and a separate mountpoint for read-only. */
#include <sys/types.h>
#include <sys/mount.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../components/hfs/core/hfs_mount.h"
_Static_assert(sizeof(void *) == 8, "arm64 mount ABI");
_Static_assert(sizeof(struct hfs_mount_args) == 48, "HFS user mount ABI");
static int failed;
#define CHECK(test) do { if (!(test)) { fprintf(stderr,"FAIL line %d: %s (errno %d)\n",__LINE__,#test,errno); failed=1; goto out; } } while (0)
static int check_file(const char *path, const char *content) {
 char b[128]={0}; int fd=open(path,O_RDONLY); if (fd<0) return 0;
 ssize_t n=read(fd,b,sizeof b); close(fd);
 struct stat st; if (stat(path,&st)) return 0;
 return n==(ssize_t)strlen(content) && !memcmp(b,content,n) &&
     st.st_uid==501 && st.st_gid==501 && (st.st_mode&07777)==0644;
}
static int
check_writable(const char *mountpoint)
{
 struct statfs fs;
 char dir[1024], from[1024], to[1024], linkpath[1024], target[16], data[16];
 int fd=-1, created=0;
 char *map=MAP_FAILED;
 static const char attr[]="com.hakios.probe";
 CHECK(!statfs(mountpoint,&fs) && !strcmp(fs.f_fstypename,"hfs") && !(fs.f_flags&MNT_RDONLY));
 CHECK(snprintf(dir,sizeof(dir),"%s/.hfs-probe.XXXXXX",mountpoint)<(int)sizeof(dir)-12);
 CHECK(mkdtemp(dir)); created=1;
 snprintf(from,sizeof(from),"%s/file",dir);
 snprintf(to,sizeof(to),"%s/renamed",dir);
 snprintf(linkpath,sizeof(linkpath),"%s/symlink",dir);
 fd=open(from,O_RDWR|O_CREAT|O_EXCL,0600);
 CHECK(fd>=0 && write(fd,"data",4)==4 && !rename(from,to));
 CHECK(!symlink("renamed",linkpath) && readlink(linkpath,target,sizeof(target))==7 && !memcmp(target,"renamed",7));
 CHECK(!setxattr(to,attr,"attr",4,0,0) && getxattr(to,attr,data,sizeof(data),0,0)==4 && !memcmp(data,"attr",4));
 CHECK(!ftruncate(fd,16384));
 map=mmap(NULL,16384,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
 CHECK(map!=MAP_FAILED && !memcmp(map,"data",4));
 memcpy(map+4096,"mapped",6);
 CHECK(!msync(map,16384,MS_SYNC) && !fsync(fd));
 CHECK(pread(fd,data,6,4096)==6 && !memcmp(data,"mapped",6));
 puts("HFS read-write checks passed (rename, symlink, xattr, mmap, fsync)");
 CHECK(!statfs(mountpoint,&fs));
 fstore_t space={.fst_flags=F_ALLOCATEALL,.fst_posmode=F_PEOFPOSMODE,
                 .fst_length=(off_t)(fs.f_bfree+1)*fs.f_bsize};
 errno=0;
 CHECK(fcntl(fd,F_PREALLOCATE,&space)==-1 && errno==ENOSPC && space.fst_bytesalloc==0);
 puts("HFS ENOSPC check passed (over-capacity F_PREALLOCATE)");
out:
 if (map!=MAP_FAILED) munmap(map,16384);
 if (fd>=0) close(fd);
 if (created) {
  unlink(from);
  unlink(to);
  unlink(linkpath);
  if (rmdir(dir)) { perror("rmdir probe"); failed=1; }
 }
 return failed;
}
int main(int argc, char **argv) {
 if (argc!=3) { fprintf(stderr,"usage: %s /dev/ufs_dsudata mountpoint | --writable mountpoint\n",argv[0]); return 2; }
 if (!strcmp(argv[1],"--writable")) return check_writable(argv[2]);
 struct hfs_mount_args args={.fspec=argv[1], .hfs_uid=(uid_t)-1,
     .hfs_gid=(gid_t)-1, .hfs_mask=(mode_t)-1,
     .hfs_encoding=(u_int32_t)-1, .flags=HFSFSMNT_EXTENDED_ARGS};
 if (mount("hfs",argv[2],MNT_RDONLY|MNT_NODEV|MNT_NOSUID,&args)) { perror("mount hfs"); return 1; }
 char path[1024], attr[32]; struct statfs fs;
 CHECK(!statfs(argv[2],&fs)); CHECK(!strcmp(fs.f_fstypename,"hfs"));
 CHECK(fs.f_flags&MNT_RDONLY); CHECK(fs.f_blocks>0 && fs.f_bfree>0);
 printf("hfs capacity=%llu free=%llu block=%u\n",(unsigned long long)fs.f_blocks,
     (unsigned long long)fs.f_bfree,fs.f_bsize);
 snprintf(path,sizeof path,"%s/hello.txt",argv[2]);
 CHECK(check_file(path,"HakiOS HFS+ read-only mount test\n"));
 CHECK(getxattr(path,"com.hakios.test",attr,sizeof attr,0,0)==10);
 CHECK(!memcmp(attr,"hfs-step-6",10));
 snprintf(path,sizeof path,"%s/test/persist.txt",argv[2]);
 CHECK(check_file(path,"userdata_gsi persistence fixture\n"));
 snprintf(path,sizeof path,"%s/must-not-exist",argv[2]);
 errno=0; int fd=open(path,O_CREAT|O_WRONLY|O_EXCL,0600);
 if (fd>=0) close(fd);
 CHECK(fd<0 && errno==EROFS);
 DIR *dir=opendir(argv[2]); CHECK(dir);
 struct dirent *entry; while ((entry=readdir(dir))) printf("entry: %s\n",entry->d_name);
 closedir(dir);
 puts("HFS read-only fixture checks passed");
out:
 if (unmount(argv[2],0)) { perror("unmount hfs"); return 1; }
 return failed;
}
