#include <plc/program_upload.h>

#include <plc/config.h>

namespace plc {

bool ProgramUpload::run(bool running)
{
    if (running || controller_.loadBuffer() == nullptr) {
        result_ = UploadResult::kNotStopped;
        return false;
    }
    refusal_ = controller_.load(data_, size_);
    if (!refusal_.ok()) {
        result_ = refusal_.error == LoadError::kBusy ? UploadResult::kNotStopped
                                                     : UploadResult::kRefused;
        return true;
    }
    // The buffer left free by the load serves to read the program back.
    uint8_t* scratch = controller_.loadBuffer();
    if (store_.save(data_, size_, scratch, kMaxProgramSize)) {
        result_ = UploadResult::kDone;
        return true;
    }
    result_ = UploadResult::kWriteFailed;
    // What runs must be what a restart would run. Without a program in flash, the new one
    // stays in memory.
    const size_t kept = store_.read(ProgramStore::Which::kActive, scratch, kMaxProgramSize);
    if (kept != 0) controller_.load(scratch, kept);
    return true;
}

bool NamedRun::run(bool)
{
    asked_ = controller_.hasProgram() && controller_.programCrc() == crc_;
    if (asked_) controller_.requestRun();
    return false;
}

}  // namespace plc
