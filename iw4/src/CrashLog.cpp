#include "StdInclude.hpp"
#include "CrashLog.hpp"

#include "Structures.hpp"

namespace IWXMVM::IW4::CrashLog
{
    namespace
    {
        constexpr const char* FILE_NAME = "IW4iris-crash.log";
        // faults written down in one run of the game: a first-chance fault the game handles itself (some code probes
        // memory that way) must not fill the disk
        constexpr LONG MAX_RECORDS = 8;

        PVOID handler = nullptr;
        volatile LONG records = 0;
        char note[128] = "";

        bool IsFault(DWORD code)
        {
            switch (code)
            {
                case EXCEPTION_ACCESS_VIOLATION:
                case EXCEPTION_ILLEGAL_INSTRUCTION:
                case EXCEPTION_PRIV_INSTRUCTION:
                case EXCEPTION_INT_DIVIDE_BY_ZERO:
                case EXCEPTION_IN_PAGE_ERROR:
                case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
                case EXCEPTION_DATATYPE_MISALIGNMENT:
                    return true;
                default:
                    return false;
            }
        }

        // "iw4x.exe+19A1E0" for an address in a module's code, false for one that isn't
        bool Describe(std::uintptr_t address, char* text, std::size_t size)
        {
            MEMORY_BASIC_INFORMATION info{};
            if (!VirtualQuery(reinterpret_cast<LPCVOID>(address), &info, sizeof(info)) || info.State != MEM_COMMIT ||
                info.Type != MEM_IMAGE ||
                !(info.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))
                return false;

            char path[MAX_PATH]{};
            if (!GetModuleFileNameA(static_cast<HMODULE>(info.AllocationBase), path, MAX_PATH))
                return false;
            const char* name = path;
            for (const char* c = path; *c; ++c)
                if (*c == '\\' || *c == '/')
                    name = c + 1;
            _snprintf_s(text, size, _TRUNCATE, "%s+%X", name,
                        static_cast<unsigned>(address - reinterpret_cast<std::uintptr_t>(info.AllocationBase)));
            return true;
        }

        bool IsReadable(std::uintptr_t address, std::size_t size)
        {
            MEMORY_BASIC_INFORMATION info{};
            if (!VirtualQuery(reinterpret_cast<LPCVOID>(address), &info, sizeof(info)) || info.State != MEM_COMMIT ||
                (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
                return false;
            const auto end = reinterpret_cast<std::uintptr_t>(info.BaseAddress) + info.RegionSize;
            return address + size <= end;
        }

        void Write(HANDLE file, const char* format, ...)
        {
            char line[512];
            va_list arguments;
            va_start(arguments, format);
            const int length = _vsnprintf_s(line, sizeof(line), _TRUNCATE, format, arguments);
            va_end(arguments);
            DWORD written = 0;
            WriteFile(file, line, length < 0 ? static_cast<DWORD>(strlen(line)) : static_cast<DWORD>(length), &written,
                      nullptr);
        }

        // Nothing here allocates or takes a lock of the mod's: the fault may have come from anywhere
        LONG CALLBACK OnException(EXCEPTION_POINTERS* exception)
        {
            const auto record = exception->ExceptionRecord;
            const auto context = exception->ContextRecord;
            if (!record || !context || !IsFault(record->ExceptionCode))
                return EXCEPTION_CONTINUE_SEARCH;
            if (InterlockedIncrement(&records) > MAX_RECORDS)
                return EXCEPTION_CONTINUE_SEARCH;

            const HANDLE file = CreateFileA(FILE_NAME, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                            OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE)
                return EXCEPTION_CONTINUE_SEARCH;

            SYSTEMTIME time{};
            GetLocalTime(&time);
            // (the instruction and the stack, by the names the 32-bit and the 64-bit game have for them)
#ifdef _WIN64
            const std::uintptr_t ip = context->Rip, sp = context->Rsp;
#else
            const std::uintptr_t ip = context->Eip, sp = context->Esp;
#endif
            using Wide = unsigned long long;
            char where[320] = "not in a module";
            Describe(ip, where, sizeof(where));

            Write(file, "\r\n==== %04u-%02u-%02u %02u:%02u:%02u.%03u  fault %08X at %08llX (%s), thread %u ====\r\n",
                  time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond, time.wMilliseconds,
                  record->ExceptionCode, static_cast<Wide>(ip), where, GetCurrentThreadId());
            if (record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record->NumberParameters >= 2)
                Write(file, "%s address %08llX\r\n",
                      record->ExceptionInformation[0] == 0   ? "reading"
                      : record->ExceptionInformation[0] == 1 ? "writing"
                                                             : "executing",
                      static_cast<Wide>(record->ExceptionInformation[1]));
#ifdef _WIN64
            Write(file, "rax %016llX rbx %016llX rcx %016llX rdx %016llX\r\nrsi %016llX rdi %016llX rbp %016llX rsp "
                        "%016llX\r\nr8  %016llX r9  %016llX r10 %016llX r11 %016llX\r\n",
                  context->Rax, context->Rbx, context->Rcx, context->Rdx, context->Rsi, context->Rdi, context->Rbp,
                  context->Rsp, context->R8, context->R9, context->R10, context->R11);
#else
            Write(file, "eax %08X ebx %08X ecx %08X edx %08X esi %08X edi %08X ebp %08X esp %08X\r\n", context->Eax,
                  context->Ebx, context->Ecx, context->Edx, context->Esi, context->Edi, context->Ebp, context->Esp);
#endif
            Write(file, "the mod: %s\r\n", note[0] ? note : "(nothing noted)");

            // the game: whether a demo plays, the connection's state, the client's time and the client game's snapshot
            const auto connection = Structures::GetClientConnection();
            Write(file, "the game: demo playing %d, connection state %d, cl.serverTime %d, cl.snap.serverTime %d, "
                        "cg.snap %08X, cg.nextSnap %08X, server commands %d/%d\r\n",
                  connection->demoplaying, static_cast<int>(Structures::GetClientUIActive()->connectionState),
                  Structures::GetServerTime(), Structures::GetSnapServerTime(),
                  // (the 32-bit game's offsets: on the 64-bit one, until its own are found, what these print isn't
                  // those pointers)
                  *reinterpret_cast<unsigned*>(Addresses::ClientGlobals + Structures::ClientGlobalsOffsets::Snap),
                  *reinterpret_cast<unsigned*>(Addresses::ClientGlobals + Structures::ClientGlobalsOffsets::NextSnap),
                  connection->lastExecutedServerCommand, connection->serverCommandSequence);

            // the code at the fault, for telling the instruction
            if (IsReadable(ip, 16))
            {
                const auto code = reinterpret_cast<const std::uint8_t*>(ip);
                Write(file, "code: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X\r\n",
                      code[0], code[1], code[2], code[3], code[4], code[5], code[6], code[7], code[8], code[9],
                      code[10], code[11], code[12], code[13], code[14], code[15]);
            }

            // The stack's words that point into a module's code: mostly return addresses, so roughly who called whom
            Write(file, "stack:\r\n");
            int found = 0;
            for (std::uintptr_t at = sp; found < 40 && at < sp + 0x2000; at += sizeof(std::uintptr_t))
            {
                if (!IsReadable(at, sizeof(std::uintptr_t)))
                    break;
                const auto value = *reinterpret_cast<const std::uintptr_t*>(at);
                char text[320];
                if (value >= 0x10000 && Describe(value, text, sizeof(text)))
                {
                    Write(file, "  sp+%04X  %08llX  %s\r\n", static_cast<unsigned>(at - sp), static_cast<Wide>(value),
                          text);
                    ++found;
                }
            }

            FlushFileBuffers(file);
            CloseHandle(file);
            return EXCEPTION_CONTINUE_SEARCH;
        }
    }  // namespace

    void Install()
    {
        if (!handler)
            handler = AddVectoredExceptionHandler(1, OnException);
        if (handler)
            LOG_INFO("IW4 crash log: faults in the game are written to {} in the game's folder", FILE_NAME);
        else
            LOG_WARN("IW4 crash log: the handler couldn't be added (error {})", GetLastError());
    }

    void Remove()
    {
        if (handler)
            RemoveVectoredExceptionHandler(handler);
        handler = nullptr;
    }

    void SetNote(const char* text)
    {
        strncpy_s(note, sizeof(note), text, _TRUNCATE);
    }
}  // namespace IWXMVM::IW4::CrashLog
