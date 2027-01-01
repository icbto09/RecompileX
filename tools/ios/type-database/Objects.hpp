#pragma once

#include "TypeDatabase.hpp"

namespace type_database {

template <class Host>
struct Map {
    uint64_t* keys = nullptr;
    uint32_t* values = nullptr;
    uint32_t room = 0;
    uint32_t size = 0;

    explicit Map(uint32_t slots) {
        keys = static_cast<uint64_t*>(Host::Allocate(sizeof(uint64_t) * slots));
        values = static_cast<uint32_t*>(Host::Allocate(sizeof(uint32_t) * slots));
        if (keys == nullptr || values == nullptr) return;
        room = slots;
        for (uint32_t index = 0; index < room; ++index) keys[index] = 0;
    }
    ~Map() {
        Host::Release(keys);
        Host::Release(values);
    }
    Map(const Map&) = delete;
    Map& operator=(const Map&) = delete;

    uint32_t Slot(uint64_t key) const {
        auto at = static_cast<uint32_t>((key * 0x9e3779b97f4a7c15u) >> 40) & (room - 1);
        while (keys[at] != 0 && keys[at] != key) at = (at + 1) & (room - 1);
        return at;
    }

    bool Add(uint64_t key, uint32_t value) {
        if (key == 0 || size >= room / 4 * 3) return false;
        const uint32_t at = Slot(key);
        if (keys[at] == key) return false;
        keys[at] = key;
        values[at] = value;
        ++size;
        return true;
    }

    uint32_t Find(uint64_t key) const {
        if (room == 0 || key == 0) return 0;
        const uint32_t at = Slot(key);
        return keys[at] == key ? values[at] : 0;
    }
};

template <class Host>
class Objects {
public:
    struct Found {
        uint64_t address;
        uint32_t type;
        uint64_t holder;
    };

    Objects(const Reader<Host>& reader, const char* const* wanted) : reader_(reader), types_(TypeSlots), seen_(ObjectSlots) {
        const Tables& tables = reader.Database();
        for (uint32_t type = 1; type < tables.typeCount; ++type) types_.Add(tables.TypeMark(type), type);
        for (; *wanted != nullptr && wantedCount_ < MostWanted; ++wanted) wanted_[wantedCount_++] = reader.TypeNamed(*wanted);
    }

    void Root(uint64_t address, uint32_t size) { Scan(address, size); }

    void Object(uint64_t address) { Meet(address, 0); }

    void Walk() {
        for (uint32_t next = 0; next < queue_.size && reads_ < MostReads; ++next) {
            const Found object = queue_.items[next];
            uint32_t size = reader_.Database().TypeSize(object.type);
            if (size > Largest) size = Largest;
            Scan(object.address, size);
        }
        typename Host::Out line;
        line.Text("objects met").Decimal(queue_.size).Text(" addresses").Decimal(seen_.size).Text(" reads").Decimal(reads_).Text(" wanted").Decimal(found_.size).Write();
    }

    uint32_t Count() const { return found_.size; }
    const Found& At(uint32_t index) const { return found_.items[index]; }
    bool Still(const Found& object) const {
        uint64_t mark = 0;
        return Host::Read(object.address, &mark, sizeof(mark)) && mark == reader_.Database().TypeMark(object.type);
    }

private:
    static constexpr uint32_t TypeSlots = 1u << 18;
    static constexpr uint32_t ObjectSlots = 1u << 20;
    static constexpr uint32_t MostWanted = 8;
    static constexpr uint32_t MostFound = 64;
    static constexpr uint32_t MostReads = 3000000;
    static constexpr uint32_t Largest = 1u << 21;
    static constexpr uint32_t Part = 1024;

    const Reader<Host>& reader_;
    Map<Host> types_;
    Map<Host> seen_;
    uint32_t wanted_[MostWanted] = {};
    uint32_t wantedCount_ = 0;
    uint32_t reads_ = 0;
    typename Array<Host>::template Of<Found> queue_;
    typename Array<Host>::template Of<Found> found_;

    void Scan(uint64_t address, uint32_t size) {
        uint64_t words[Part / 8];
        for (uint32_t at = 0; at < size; at += Part) {
            const uint32_t part = size - at < Part ? (size - at) / 8 * 8 : Part;
            ++reads_;
            if (part == 0 || !Host::Read(address + at, words, part)) return;
            for (uint32_t word = 0; word < part / 8; ++word) Meet(words[word], address);
        }
    }

    void Meet(uint64_t address, uint64_t holder) {
        if (address < 0x10000 || address % 8 != 0 || address >> 48 != 0 || reads_ >= MostReads || !seen_.Add(address, 1)) return;
        uint64_t mark = 0;
        ++reads_;
        if (!Host::Read(address, &mark, sizeof(mark))) return;
        const uint32_t type = types_.Find(mark);
        if (type == 0) return;
        const Found object{address, type, holder};
        queue_.Add(object, ObjectSlots);
        for (uint32_t index = 0; index < wantedCount_; ++index)
            if (wanted_[index] == type) found_.Add(object, MostFound);
    }
};

}
