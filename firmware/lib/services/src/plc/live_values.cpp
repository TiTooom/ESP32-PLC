#include <plc/live_values.h>

#include <plc/config.h>

namespace plc {
namespace {

size_t sizeOf(Area area)
{
    switch (area) {
        case Area::kI:
        case Area::kQ:
        case Area::kM: return kMaxBits;
        case Area::kIW:
        case Area::kQW: return kMaxWords;
        case Area::kD: return kMaxDataCells;
        case Area::kS: break;  // texts are not watched
    }
    return 0;
}

int32_t valueOf(const Memory& memory, const WatchItem& item)
{
    switch (item.area) {
        case Area::kI: return memory.input.bits[item.index];
        case Area::kQ: return memory.output.bits[item.index];
        case Area::kM: return memory.memoryBits[item.index];
        case Area::kIW: return memory.input.words[item.index];
        case Area::kQW: return memory.output.words[item.index];
        case Area::kD: return memory.data[item.index];
        case Area::kS: break;
    }
    return 0;
}

// Takes one address such as "QW12" off the text.
bool readItem(std::string_view& text, WatchItem& item)
{
    struct Name {
        std::string_view letters;
        Area area;
    };
    // The longer names first.
    static constexpr Name kNames[] = {{"IW", Area::kIW}, {"QW", Area::kQW}, {"I", Area::kI},
                                      {"Q", Area::kQ},   {"M", Area::kM},   {"D", Area::kD}};
    for (const Name& name : kNames) {
        if (text.substr(0, name.letters.size()) != name.letters) continue;
        text.remove_prefix(name.letters.size());
        size_t digits = 0;
        uint32_t index = 0;
        while (!text.empty() && text.front() >= '0' && text.front() <= '9' && digits < 5) {
            index = index * 10 + static_cast<uint32_t>(text.front() - '0');
            text.remove_prefix(1);
            ++digits;
        }
        if (digits == 0 || index >= sizeOf(name.area) ||
            (!text.empty() && text.front() != ' ')) {
            return false;
        }
        item = {name.area, static_cast<uint16_t>(index)};
        return true;
    }
    return false;
}

}  // namespace

size_t parseWatch(std::string_view text, WatchItem (&items)[kMaxWatched])
{
    size_t count = 0;
    for (;;) {
        while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
        if (text.empty()) return count;
        if (count == kMaxWatched || !readItem(text, items[count])) return 0;
        ++count;
    }
}

uint32_t LiveValues::watch(const WatchItem* items, size_t count)
{
    if (items == nullptr || count == 0 || count > kMaxWatched) return 0;
    for (size_t i = 0; i < count; ++i) {
        if (items[i].index >= sizeOf(items[i].area)) return 0;
    }
    if (++views_ == 0) views_ = 1;
    List& list = lists_.writeSlot();
    list.view = views_;
    list.count = static_cast<uint16_t>(count);
    for (size_t i = 0; i < count; ++i) list.items[i] = items[i];
    lists_.publish();
    view_ = views_;
    return view_;
}

void LiveValues::stop()
{
    List& list = lists_.writeSlot();
    list.view = 0;
    list.count = 0;
    lists_.publish();
    view_ = 0;
}

const LiveFrame* LiveValues::next()
{
    if (view_ == 0) return nullptr;
    const LiveFrame& frame = frames_.read();
    if (frame.view != view_ || frame.number == read_) return nullptr;
    read_ = frame.number;
    return &frame;
}

void LiveValues::observe(const Memory& memory, uint32_t nowMs)
{
    const List& list = lists_.read();
    if (list.count == 0 || (sampled_ && nowMs - sampledMs_ < kLivePeriodMs)) return;
    sampled_ = true;
    sampledMs_ = nowMs;
    LiveFrame& frame = frames_.writeSlot();
    frame.view = list.view;
    frame.number = ++frameCount_;
    frame.ms = nowMs;
    frame.count = list.count;
    // The web side checked every address of the list.
    for (size_t i = 0; i < list.count; ++i) frame.values[i] = valueOf(memory, list.items[i]);
    frames_.publish();
}

}  // namespace plc
