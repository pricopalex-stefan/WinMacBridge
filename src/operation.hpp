#pragma once

#include "windows.hpp"

struct Cancelled {};

// One reusable manual-reset event per worker. The caller retains the buffer
// until the operation completes, even after a timeout, stop or disconnect.
class Operation {
    Handle event{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
public:
    template<typename Start>
    DWORD transfer(HANDLE file, HANDLE cancel, DWORD timeout, const char* label, Start start) {
        ResetEvent(event);
        OVERLAPPED ov{};
        ov.hEvent = event;
        DWORD bytes = 0;
        if (!start(&ov)) {
            if (GetLastError() != ERROR_IO_PENDING) require(FALSE, label);
            HANDLE events[]{event, cancel};
            auto status = WaitForMultipleObjects(cancel ? 2 : 1, events, FALSE, timeout);
            if (status != WAIT_OBJECT_0) {
                CancelIoEx(file, &ov);
                GetOverlappedResult(file, &ov, &bytes, TRUE);
                if (status == WAIT_OBJECT_0 + 1) throw Cancelled{};
                throw std::runtime_error(std::string(label) + " timed out or wait failed");
            }
        }
        require(GetOverlappedResult(file, &ov, &bytes, TRUE), label);
        return bytes;
    }
};
