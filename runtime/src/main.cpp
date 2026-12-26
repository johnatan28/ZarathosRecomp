#include "ps2_runtime.h"

#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <system_error>
#include <vector>

extern "C" void ps2x_vu1_rec_flush();

int zrSelfTest(PS2Runtime &runtime, const std::string &file); // selftest.cpp

namespace
{
    constexpr uint32_t kExpectedElfCrc32 = 0xF943DBA7u; // SLUS_213.06, 4,936,852 bytes

    uint32_t fileCrc32(const std::filesystem::path &path)
    {
        std::ifstream in(path, std::ios::binary);
        std::vector<char> part(1 << 16);
        uint32_t crc = ~0u;
        while (in)
        {
            in.read(part.data(), static_cast<std::streamsize>(part.size()));
            for (std::streamsize i = 0; i < in.gcount(); ++i)
            {
                crc ^= static_cast<unsigned char>(part[static_cast<size_t>(i)]);
                for (int bit = 0; bit < 8; ++bit)
                    crc = (crc >> 1) ^ ((crc & 1u) != 0u ? 0xEDB88320u : 0u);
            }
        }
        return ~crc;
    }

    void setupTerminateLogger()
    {
        std::set_terminate([]()
                           {
                               std::cerr << "[ZarathosRecomp][terminate] unhandled exception" << std::endl;
                               const std::exception_ptr ep = std::current_exception();
                               if (ep)
                               {
                                   try
                                   {
                                       std::rethrow_exception(ep);
                                   }
                                   catch (const std::system_error &e)
                                   {
                                       std::cerr << "[ZarathosRecomp][terminate] std::system_error code="
                                                 << e.code().value()
                                                 << " category=" << e.code().category().name()
                                                 << " message=" << e.what() << std::endl;
                                   }
                                   catch (const std::exception &e)
                                   {
                                       std::cerr << "[ZarathosRecomp][terminate] std::exception: "
                                                 << e.what() << std::endl;
                                   }
                                   catch (...)
                                   {
                                       std::cerr << "[ZarathosRecomp][terminate] non-std exception" << std::endl;
                                   }
                               }
                               std::abort();
                           });
    }

    std::filesystem::path resolveElfPath(int argc, char *argv[])
    {
        if (argc >= 2 && argv[1] && argv[1][0] != '\0')
        {
            return std::filesystem::path(argv[1]);
        }
#if defined(GHOSTCOMP_DEFAULT_ELF)
        const std::filesystem::path defaultPath(GHOSTCOMP_DEFAULT_ELF);
        if (defaultPath.is_absolute())
        {
            return defaultPath;
        }
        return (std::filesystem::current_path() / defaultPath).lexically_normal();
#else
        throw std::runtime_error("Pass the guest PS2 ELF path as argv[1] (e.g. game/SLUS_213.06).");
#endif
    }
}

int main(int argc, char *argv[])
{
    setupTerminateLogger();

    // Rasterize on a GS worker thread by default (~27% faster in 3D scenes); export
    // PS2X_GS_ASYNC=0 to force the synchronous CPU backend.
    if (!std::getenv("PS2X_GS_ASYNC"))
    {
#if defined(_WIN32)
        _putenv_s("PS2X_GS_ASYNC", "1");
#else
        setenv("PS2X_GS_ASYNC", "1", 0);
#endif
    }

    try
    {
        const std::filesystem::path elfPath = resolveElfPath(argc, argv);
        const std::string elfPathStr = elfPath.string();

        std::cout << "[ZarathosRecomp] Starting Ghost Rider (PS2) native PC recompilation runner" << std::endl;
        std::cout << "[ZarathosRecomp] Guest ELF: " << elfPathStr << std::endl;

        if (!std::filesystem::exists(elfPath))
        {
            std::cerr << "[ZarathosRecomp] Error: ELF not found at '" << elfPathStr << "'." << std::endl;
            std::cerr << "[ZarathosRecomp] Place your legally extracted SLUS_213.06 in game/ or pass its path as argv[1]." << std::endl;
            return 1;
        }

        // Every function here was translated from ONE executable, the USA disc's. With any other the game would crash in some random
        // place, so say it instead. (European PS2 version: SLES-54317. ZR_ANY_ELF=1 skips the check, for development.)
        if (const char *any = std::getenv("ZR_ANY_ELF"); any == nullptr || *any != '1')
        {
            const uint32_t crc = fileCrc32(elfPath);
            if (crc != kExpectedElfCrc32)
            {
                std::cerr << "[ZarathosRecomp] Error: this is not the supported executable. CRC-32 is 0x" << std::hex << crc << ", expected 0x"
                          << kExpectedElfCrc32 << std::dec << ".\n[ZarathosRecomp] Only Ghost Rider for PS2, USA version (NTSC-U, SLUS-21306, SLUS_213.06, VER 1.01) works." << std::endl;
                std::_Exit(3);
            }
        }

        const std::string windowTitle = "Ghost Rider (PS2) | Zarathos Recomp";

        PS2Runtime runtime;
        if (!runtime.initialize(windowTitle.c_str()))
        {
            std::cerr << "[ZarathosRecomp] Failed to initialize PS2Runtime." << std::endl;
            return 1;
        }

        if (!runtime.loadELF(elfPathStr))
        {
            std::cerr << "[ZarathosRecomp] Failed to load ELF: " << elfPathStr << std::endl;
            return 1;
        }

        if (const char *cases = std::getenv("ZR_SELFTEST"); cases != nullptr && *cases != '\0')
            std::_Exit(zrSelfTest(runtime, cases)); // compares native routines with the game's own, without the disc

        std::cout << "[ZarathosRecomp] ELF loaded successfully. Entering recompiled guest execution..." << std::endl;
        runtime.run();

        // Window closed (game thread already joined): _Exit skips destructors, so save the VU1 recording here.
        ps2x_vu1_rec_flush();
        std::cout.flush();
        std::cerr.flush();
        std::_Exit(0);
    }
    catch (const std::exception &e)
    {
        std::cerr << "[ZarathosRecomp] Fatal exception: " << e.what() << std::endl;
    }
    catch (...)
    {
        std::cerr << "[ZarathosRecomp] Fatal unknown exception." << std::endl;
    }

    std::cout.flush();
    std::cerr.flush();
    std::_Exit(1);
}
