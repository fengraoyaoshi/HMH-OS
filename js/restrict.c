/* An unprivileged QuickJS process gets anonymous memory, time and futexes.
 * There is deliberately no open, socket, clone, exec, signal-sending, ptrace,
 * writable file descriptor or executable mapping facility here. */
#define _GNU_SOURCE
#include <stddef.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <grp.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>

#define ALLOW(n) BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,SYS_##n,0,1), \
                 BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ALLOW)
#define MEMORY(n) BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,SYS_##n,0,4), \
    BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,args[2])), \
    BPF_JUMP(BPF_JMP|BPF_JSET|BPF_K,PROT_EXEC,0,1), \
    BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ERRNO|EPERM), \
    BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ALLOW)
int restrict_script(void)
{
#if !defined(__x86_64__)
    return 0;
#else
    if(geteuid()==0 && (setgroups(0,NULL) || setgid(65534) || setuid(65534))) return 0;
    if(prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0) || prctl(PR_SET_DUMPABLE,0) ||
       prctl(PR_SET_PDEATHSIG,SIGKILL) || getppid()==1) return 0;
    struct rlimit core={0,0},mem={64u<<20,64u<<20},cpu={30,30};
    if(setrlimit(RLIMIT_CORE,&core) || setrlimit(RLIMIT_AS,&mem) || setrlimit(RLIMIT_CPU,&cpu))
        return 0;
    /* The launcher already closed inherited fds. Drop stdin/out/err too. */
    if(syscall(SYS_close_range,0,~0u,0)<0) {
        long n=sysconf(_SC_OPEN_MAX);
        if(n<0 || n>1048576) return 0;
        for(int i=0;i<n;i++) close(i);
    }
    struct sock_filter policy[]={
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,arch)),
        BPF_JUMP(BPF_JMP|BPF_JEQ|BPF_K,AUDIT_ARCH_X86_64,1,0),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_LD|BPF_W|BPF_ABS,offsetof(struct seccomp_data,nr)),
        ALLOW(exit),ALLOW(exit_group),ALLOW(clock_gettime),ALLOW(gettimeofday),
        ALLOW(time),ALLOW(getrandom),ALLOW(futex),ALLOW(restart_syscall),
        ALLOW(rt_sigreturn),ALLOW(rt_sigprocmask),ALLOW(brk),
        ALLOW(munmap),ALLOW(madvise),ALLOW(mremap),MEMORY(mmap),MEMORY(mprotect),
        BPF_STMT(BPF_RET|BPF_K,SECCOMP_RET_ERRNO|EPERM)
    };
    struct sock_fprog program={.len=sizeof policy/sizeof policy[0],.filter=policy};
    return prctl(PR_SET_SECCOMP,SECCOMP_MODE_FILTER,&program)==0;
#endif
}
