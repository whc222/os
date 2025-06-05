// init: The initial user-level program

#include <types.h>
#include <stat.h>
#include <lock/lock.h>
#include <fs/fs.h>
#include <fs/file.h>
#include "user/user.h"
#include <fcntl.h>

char *argv[] = { "sh", 0 };

int
main(void)
{
  int pid, wpid;

  if(open("console", O_RDWR) < 0){
    mknod("console", CONSOLE, 0);
    open("console", O_RDWR);
  }
  dup(0);  // stdout
  dup(0);  // stderr

  printf("init: Console initialized.\n"); // Added for clarity

  // ---- Attempt to mount the Ext4 filesystem ----
  printf("init: Attempting to mount Ext4 filesystem...\n");
  // int mount_ext4fs(const char *source_spec_ignored, 
  //                  const char *target_vfs_path_ignored, 
  //                  const char *fstype_ignored, 
  //                  int flags_ignored);
  // Since your sys_mount_ext4fs currently hardcodes parameters, we can pass NULLs or placeholders.
  // When you implement parameter passing from user space, these will be actual values.
  if (mount_ext4fs() < 0) { 
      printf("init: Failed to mount Ext4 filesystem.\n");
      // Decide what to do on failure:
      // 1. Panic/exit (if Ext4 is critical for further boot)
      // 2. Continue (if Ext4 is optional or for testing specific parts)
      // For now, let's print an error and continue to try starting the shell.
      // exit(1); // Or, continue if shell doesn't depend on this mount
  } else {
      printf("init: Ext4 filesystem mount syscall successful (check kernel logs for details).\n");
      // At this point, if the syscall returned 0, lwext4 (in kernel)
      // should have attempted the mount. Check kernel printf output.
      // Now you could try to access files on the (conceptually) mounted FS,
      // but that requires VFS integration.
      // For example, if you mounted at "/e4test" in VFS:
      // int fd = open("/e4test/somefile.txt", O_RDONLY);
      // if(fd >= 0){
      //   printf("init: Successfully opened a file on ext4!\n");
      //   close(fd);
      // } else {
      //   printf("init: Failed to open file on ext4 (VFS integration needed).\n");
      // }
  }
  // ---------------------------------------------

  for(;;){
    printf("init: starting sh\n");
    pid = fork();
    if(pid < 0){
      printf("init: fork failed\n");
      exit(1);
    }
    if(pid == 0){
      exec("sh", argv);
      printf("init: exec sh failed\n");
      exit(1);
    }

    for(;;){
      // this call to wait() returns if the shell exits,
      // or if a parentless process exits.
      wpid = wait((int *) 0);
      if(wpid == pid){
        // the shell exited; restart it.
        break;
      } else if(wpid < 0){
        printf("init: wait returned an error\n");
        exit(1);
      } else {
        // it was a parentless process; do nothing.
      }
    }
  }
}
