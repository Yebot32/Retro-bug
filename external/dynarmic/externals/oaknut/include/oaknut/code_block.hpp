// SPDX-FileCopyrightText: Copyright (c) 2022 merryhime <https://mary.rs>
// SPDX-License-Identifier: MIT

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <new>

#if defined(_WIN32)
#    define NOMINMAX
#    include <windows.h>
#elif defined(__APPLE__)
#    include <TargetConditionals.h>
#    include <dlfcn.h>
#    include <libkern/OSCacheControl.h>
#    include <mach/mach.h>
#    include <sys/sysctl.h>
#    include <pthread.h>
#    include <sys/mman.h>
#    include <unistd.h>
#else
#    include <sys/mman.h>
#endif

namespace oaknut {

#if defined(__APPLE__) && TARGET_OS_IPHONE
namespace detail {

/// StikDebug's "universal" protocol: the attached debugger writes one byte into every page of the region, which is
/// what lets iOS 26+ run code the app writes there afterwards.
__attribute__((noinline, naked)) inline void JitPrepareRegion(void*, std::size_t)
{
    asm("mov x16, #1\n"
        "brk #0xf00d\n"
        "ret");
}

/// A breakpoint with nobody attached kills the process, so it is only executed under a live debugger.
inline bool Traced()
{
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, ::getpid()};
    struct kinfo_proc info = {};
    std::size_t size = sizeof(info);
    return ::sysctl(mib, 4, &info, &size, nullptr, 0) == 0 && (info.kp_proc.p_flag & P_TRACED) != 0;
}

}  // namespace detail
#endif

class CodeBlock {
public:
    explicit CodeBlock(std::size_t size)
        : m_size(size)
    {
#if defined(_WIN32)
        m_memory = (std::uint32_t*)VirtualAlloc(nullptr, size, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
#elif defined(__APPLE__)
        // RetroBug (patches/dynarmic/0011): iOS uses the same MAP_JIT mapping as macOS. The old iOS path
        // mapped R|X and flipped to R|W through mprotect, which the kernel accepts and then refuses to
        // execute: a writable code page loses its code signature, so the first call into a freshly
        // emitted Tier J block died with an uncatchable SIGKILL and no crash report (builds 36-38). A
        // MAP_JIT mapping is what the kernel grants to a launch with JIT permission, and it fails with
        // EPERM otherwise, which makes the construction itself the honest capability test.
        m_memory = (std::uint32_t*)mmap(nullptr, size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_ANON | MAP_PRIVATE | MAP_JIT, -1, 0);
#    if TARGET_OS_IPHONE
        // RetroBug (patches/dynarmic/0014): a sideloaded app is refused MAP_JIT even after a debugger attached
        // (StikDebug). Such a process may run a mapping born R|X, and write it through a second R|W view of the
        // same pages. Flipping one mapping's protection does not work (SIGBUS on first run, iOS 27). The app only
        // selects the JIT when one of the two grants is present.
        if (m_memory == MAP_FAILED) {
            m_memory = (std::uint32_t*)mmap(nullptr, size, PROT_READ | PROT_EXEC, MAP_ANON | MAP_PRIVATE, -1, 0);
            if (m_memory != MAP_FAILED) {
                if (detail::Traced())
                    detail::JitPrepareRegion(m_memory, size);
                vm_address_t alias = 0;
                vm_prot_t cur = 0, max = 0;
                if (vm_remap(mach_task_self(), &alias, size, 0, VM_FLAGS_ANYWHERE, mach_task_self(),
                             reinterpret_cast<vm_address_t>(m_memory), false, &cur, &max, VM_INHERIT_NONE) != KERN_SUCCESS
                    || mprotect(reinterpret_cast<void*>(alias), size, PROT_READ | PROT_WRITE) != 0) {
                    munmap(m_memory, size);
                    throw std::bad_alloc{};
                }
                m_alias = reinterpret_cast<std::uint32_t*>(alias);
            }
        }
#    endif
#elif defined(__NetBSD__)
        m_memory = (std::uint32_t*)mmap(nullptr, size, PROT_MPROTECT(PROT_READ | PROT_WRITE | PROT_EXEC), MAP_ANON | MAP_PRIVATE, -1, 0);
#elif defined(__OpenBSD__)
        m_memory = (std::uint32_t*)mmap(nullptr, size, PROT_READ | PROT_EXEC, MAP_ANON | MAP_PRIVATE, -1, 0);
#else
        m_memory = (std::uint32_t*)mmap(nullptr, size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_ANON | MAP_PRIVATE, -1, 0);
#endif

#if defined(_WIN32)
        if (m_memory == nullptr) {
#else
        // mmap reports failure as MAP_FAILED, not null; treating that as a buffer is a write to -1.
        if (m_memory == MAP_FAILED) {
            m_memory = nullptr;
#endif
            throw std::bad_alloc{};
        }
    }

    ~CodeBlock()
    {
        if (m_memory == nullptr)
            return;

#if defined(_WIN32)
        VirtualFree((void*)m_memory, 0, MEM_RELEASE);
#else
        munmap(m_memory, m_size);
        if (m_alias != nullptr)
            munmap(m_alias, m_size);
#endif
    }

    CodeBlock(const CodeBlock&) = delete;
    CodeBlock& operator=(const CodeBlock&) = delete;
    CodeBlock(CodeBlock&&) = delete;
    CodeBlock& operator=(CodeBlock&&) = delete;

    std::uint32_t* ptr() const
    {
        return m_memory;
    }

    /// Where to write the code that runs at ptr().
    std::uint32_t* wptr() const
    {
        return m_alias != nullptr ? m_alias : m_memory;
    }

    void protect()
    {
#if defined(__APPLE__)
        // RetroBug (patches/dynarmic/0011): MAP_JIT pages are switched, not mprotect()ed — on iOS the
        // mprotect flip leaves a page the kernel will kill on execution. The toggle is per thread, which
        // is exactly the scope of a code emission.
        if (m_alias == nullptr)
            set_write_protected(true);
#elif defined(__NetBSD__) || defined(__OpenBSD__)
        mprotect(m_memory, m_size, PROT_READ | PROT_EXEC);
#endif
    }

    void unprotect()
    {
#if defined(__APPLE__)
        if (m_alias == nullptr)
            set_write_protected(false);
#elif defined(__NetBSD__) || defined(__OpenBSD__)
        mprotect(m_memory, m_size, PROT_READ | PROT_WRITE);
#endif
    }

    void invalidate(std::uint32_t* mem, std::size_t size)
    {
#if defined(__APPLE__)
        sys_icache_invalidate(mem, size);
#elif defined(_WIN32)
        FlushInstructionCache(GetCurrentProcess(), mem, size);
#else
        static std::size_t icache_line_size = 0x10000, dcache_line_size = 0x10000;

        std::uint64_t ctr;
        __asm__ volatile("mrs %0, ctr_el0"
                         : "=r"(ctr));

        const std::size_t isize = icache_line_size = std::min<std::size_t>(icache_line_size, 4 << ((ctr >> 0) & 0xf));
        const std::size_t dsize = dcache_line_size = std::min<std::size_t>(dcache_line_size, 4 << ((ctr >> 16) & 0xf));

        const std::uintptr_t end = (std::uintptr_t)mem + size;

        for (std::uintptr_t addr = ((std::uintptr_t)mem) & ~(dsize - 1); addr < end; addr += dsize) {
            __asm__ volatile("dc cvau, %0"
                             :
                             : "r"(addr)
                             : "memory");
        }
        __asm__ volatile("dsb ish\n"
                         :
                         :
                         : "memory");

        for (std::uintptr_t addr = ((std::uintptr_t)mem) & ~(isize - 1); addr < end; addr += isize) {
            __asm__ volatile("ic ivau, %0"
                             :
                             : "r"(addr)
                             : "memory");
        }
        __asm__ volatile("dsb ish\nisb\n"
                         :
                         :
                         : "memory");
#endif
    }

    void invalidate_all()
    {
        invalidate(m_memory, m_size);
    }

protected:
    std::uint32_t* m_memory;
    std::size_t m_size = 0;

private:
    std::uint32_t* m_alias = nullptr;  ///< no MAP_JIT grant: the R|W view of the R|X mapping

    /// RetroBug (patches/dynarmic/0011): the public iOS SDK marks `pthread_jit_write_protect_np`
    /// unavailable, but libsystem exports it and a MAP_JIT page needs exactly that toggle — without it a
    /// store to the code page faults. Resolve it at run time (the macOS API is declared, so it is called
    /// directly there); if the symbol is ever absent, fall back to an mprotect of the mapping.
    void set_write_protected(bool enabled)
    {
#if defined(__APPLE__)
#    if TARGET_OS_IPHONE
        using Toggle = void (*)(int);
        static const Toggle toggle =
            reinterpret_cast<Toggle>(::dlsym(RTLD_DEFAULT, "pthread_jit_write_protect_np"));
        if (toggle != nullptr) {
            toggle(enabled ? 1 : 0);
            return;
        }
        ::mprotect(m_memory, m_size, enabled ? (PROT_READ | PROT_EXEC) : (PROT_READ | PROT_WRITE));
#    else
        pthread_jit_write_protect_np(enabled ? 1 : 0);
#    endif
#else
        (void)enabled;
#endif
    }
};

}  // namespace oaknut
