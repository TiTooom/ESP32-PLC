// A new program: loaded and saved by the scan task, between two cycles.
#pragma once

#include <cstddef>
#include <cstdint>

#include <plc/controller.h>
#include <plc/program.h>
#include <plc/program_store.h>
#include <plc/scan_mailbox.h>

namespace plc {

enum class UploadResult : uint8_t {
    kDone,
    kNotStopped,   // a program runs, or a fault waits for its acknowledge
    kRefused,      // by the check of the program: see refusal
    kWriteFailed,  // not kept: the program in flash is in use again
    kNoAnswer,     // the scan task did not take the job
};

// Set the program, call the mailbox, then read the result. The scan task is the one of
// the runner that uses the same controller and store.
class ProgramUpload final : public ScanJob {
public:
    ProgramUpload(Controller& controller, ProgramStore& store)
        : controller_(controller), store_(store)
    {
    }

    // The data must stay until the job is done.
    void set(const uint8_t* data, size_t size)
    {
        data_ = data;
        size_ = size;
        result_ = UploadResult::kNoAnswer;
        refusal_ = {};
    }
    bool run(bool running) override;

    UploadResult result() const { return result_; }
    LoadResult refusal() const { return refusal_; }  // with kRefused

private:
    Controller& controller_;
    ProgramStore& store_;
    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
    UploadResult result_ = UploadResult::kNoAnswer;
    LoadResult refusal_;
};

// A run asked for one program: given to the engine only if it holds that very one. Done
// by the scan task, so that no load can come between the comparison and the request.
class NamedRun final : public ScanJob {
public:
    explicit NamedRun(Controller& controller, uint32_t crc)
        : controller_(controller), crc_(crc)
    {
    }

    bool run(bool running) override;

    bool asked() const { return asked_; }  // false: the program held is another, or none

private:
    Controller& controller_;
    const uint32_t crc_;
    bool asked_ = false;
};

}  // namespace plc
