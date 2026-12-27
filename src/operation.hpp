#pragma once

#include "windows.hpp"

struct Cancelled {};

// One event and OVERLAPPED per in-flight request. Buffers must outlive
// the operation, including cancellation on exception or disconnect.
class Operation {
    Handle event{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    OVERLAPPED ov{};
    HANDLE file{};
    const char* label{};
    bool immediate{};
    void drain() noexcept {
        if (!file) return;
        DWORD bytes{};
        if (!ready()) CancelIoEx(file, &ov);
        GetOverlappedResult(file, &ov, &bytes, TRUE);
        file = nullptr;
    }
public:
    ~Operation() { drain(); }
    HANDLE signal() const { return event; }
    bool ready() const { return immediate || WaitForSingleObject(event, 0) == WAIT_OBJECT_0; }

    template<typename Start>
    void submit(HANDLE handle, const char* action, Start start) {
        if (file) throw std::logic_error("Overlapping reuse of I/O request");
        require(ResetEvent(event), "Reset I/O event");
        ov = {};
        ov.hEvent = event;
        immediate = start(&ov) != FALSE;
        if (!immediate && GetLastError() != ERROR_IO_PENDING) require(FALSE, action);
        file = handle;
        label = action;
    }

    DWORD finish(HANDLE cancel, DWORD timeout) {
        if (!file) throw std::logic_error("No pending I/O request");
        if (!ready()) {
            HANDLE events[]{event, cancel};
            auto status = WaitForMultipleObjects(cancel ? 2 : 1, events, FALSE, timeout);
            if (status != WAIT_OBJECT_0) {
                drain();
                if (status == WAIT_OBJECT_0 + 1) throw Cancelled{};
                throw std::runtime_error(std::string(label) + " timed out or wait failed");
            }
        }
        DWORD bytes{};
        HANDLE active = file;
        file = nullptr;
        require(GetOverlappedResult(active, &ov, &bytes, TRUE), label);
        return bytes;
    }

    template<typename Start>
    DWORD transfer(HANDLE handle, HANDLE cancel, DWORD timeout, const char* action, Start start) {
        submit(handle, action, start);
        return finish(cancel, timeout);
    }
};
