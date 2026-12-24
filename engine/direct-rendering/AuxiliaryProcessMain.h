/*
 * Copyright (C) 2014 Igalia S.L.
 * Copyright (C) 2021 Sony Interactive Entertainment Inc.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

#pragma once

#include <string.h>

#include <dlfcn.h>
#include <sys/resource.h>
#include <unistd.h>

#if !PLATFORM(COCOA)

#include "AuxiliaryProcess.h"
#include "WebKit2Initialize.h"
#include <wtf/NeverDestroyed.h>
#include <wtf/RunLoop.h>
#include <wtf/RuntimeApplicationChecks.h>

namespace WebKit {

class AuxiliaryProcessMainCommon {
public:
    AuxiliaryProcessMainCommon();
    bool parseCommandLine(int argc, char** argv);

protected:
    AuxiliaryProcessInitializationParameters m_parameters;
};

template<typename AuxiliaryProcessType, bool HasSingleton = true>
class AuxiliaryProcessMainBase : public AuxiliaryProcessMainCommon {
public:
    virtual bool platformInitialize() { return true; }
    virtual void platformFinalize() { }

    virtual void initializeAuxiliaryProcess(AuxiliaryProcessInitializationParameters&& parameters)
    {
        if constexpr (HasSingleton)
            AuxiliaryProcessType::singleton().initialize(WTF::move(parameters));
    }

    int run(int argc, char** argv)
    {
        // Diagnostics: optional stderr redirect plus startup facts (pid,
        // rlimits, relevant env, library path) for app vs shell comparison.
        {
            const char* stderrPath = getenv("BB10_WEB_STDERR");
            if (!stderrPath)
                stderrPath = "/tmp/web-stderr.txt";
            char actualPath[700];
            if (argc > 0 && argv[0] && strstr(argv[0], "NetworkProcess"))
                snprintf(actualPath, sizeof actualPath, "%s.network", stderrPath);
            else
                snprintf(actualPath, sizeof actualPath, "%s", stderrPath);
            (void)freopen(actualPath, "a", stderr);
            setvbuf(stderr, nullptr, _IONBF, 0);
        }
        fprintf(stderr, "web-start pid=%d ppid=%d\n", (int)getpid(), (int)getppid());
        {
            struct rlimit limit;
            if (getrlimit(RLIMIT_AS, &limit) == 0)
                fprintf(stderr, "web-start rlimit AS cur=%llu max=%llu\n", (unsigned long long)limit.rlim_cur, (unsigned long long)limit.rlim_max);
            if (getrlimit(RLIMIT_DATA, &limit) == 0)
                fprintf(stderr, "web-start rlimit DATA cur=%llu max=%llu\n", (unsigned long long)limit.rlim_cur, (unsigned long long)limit.rlim_max);
            if (getrlimit(RLIMIT_STACK, &limit) == 0)
                fprintf(stderr, "web-start rlimit STACK cur=%llu max=%llu\n", (unsigned long long)limit.rlim_cur, (unsigned long long)limit.rlim_max);
            if (getrlimit(RLIMIT_NOFILE, &limit) == 0)
                fprintf(stderr, "web-start rlimit NOFILE cur=%llu max=%llu\n", (unsigned long long)limit.rlim_cur, (unsigned long long)limit.rlim_max);
        }
        {
            static const char* keys[] = { "LD_LIBRARY_PATH", "GRAPHICS_ROOT", "ADRENO", "HOME", "TMPDIR", "BB10_PRESENT_QUAD", "BB10_QUAD_STAGE", "JSC_useJIT", "WEBKIT_DISABLE_COMPOSITING_MODE" };
            for (auto* key : keys) {
                const char* value = getenv(key);
                fprintf(stderr, "web-start env %s=%s\n", key, value ? value : "");
            }
        }

        {
            Dl_info info;
            void* sym = dlsym(RTLD_DEFAULT, "webkit_web_context_new");
            if (sym && dladdr(sym, &info) && info.dli_fname)
                fprintf(stderr, "web-start libWPEWebKit=%s base=%p\n", info.dli_fname, info.dli_fbase);
            else
                fprintf(stderr, "web-start libWPEWebKit lookup failed\n");
        }

        // setAuxiliaryProcessType() should be called before we construct
        // and initialize the AuxiliaryProcess. This is so isInXXXProcess()
        // checks are valid.
        m_parameters.processType = AuxiliaryProcessType::processType;
        setAuxiliaryProcessType(m_parameters.processType);

        fprintf(stderr, "web-step before platformInitialize\n");
        if (!platformInitialize())
            return EXIT_FAILURE;

        fprintf(stderr, "web-step before parseCommandLine argc=%d\n", argc);
        if (!parseCommandLine(argc, argv))
            return EXIT_FAILURE;

        fprintf(stderr, "web-step before InitializeWebKit2\n");
        InitializeWebKit2();

        fprintf(stderr, "web-step before initializeAuxiliaryProcess\n");
        initializeAuxiliaryProcess(WTF::move(m_parameters));
        fprintf(stderr, "web-step before RunLoop::run\n");
        RunLoop::run();
        fprintf(stderr, "web-step after RunLoop::run\n");
        platformFinalize();

        return EXIT_SUCCESS;
    }
};

template<typename AuxiliaryProcessType>
class AuxiliaryProcessMainBaseNoSingleton : public AuxiliaryProcessMainBase<AuxiliaryProcessType, false> {
public:
    AuxiliaryProcessType& process() { return *m_process; };

    void initializeAuxiliaryProcess(AuxiliaryProcessInitializationParameters&& parameters) override
    {
        m_process = AuxiliaryProcessType::create(WTF::move(parameters));
    }

protected:
    RefPtr<AuxiliaryProcessType> m_process;
};

template<typename AuxiliaryProcessMainType>
int AuxiliaryProcessMain(int argc, char** argv)
{
    NeverDestroyed<AuxiliaryProcessMainType> auxiliaryMain;

    return auxiliaryMain->run(argc, argv);
}

} // namespace WebKit

#endif // !PLATFORM(COCOA)
