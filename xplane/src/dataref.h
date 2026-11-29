// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Thin wrapper around XPLMDataRef lookups and reads. Main thread only.

#include <XPLMDataAccess.h>

#include <string>
#include <vector>

namespace vrknob::xp {

class Dataref {
public:
    Dataref() = default;
    explicit Dataref(std::string name) : name_(std::move(name)) {}

    /// Looks the dataref up (again). Returns true when found.
    bool find() {
        ref_ = XPLMFindDataRef(name_.c_str());
        types_ = ref_ ? XPLMGetDataRefTypes(ref_) : 0;
        return ref_ != nullptr;
    }
    [[nodiscard]] bool valid() const { return ref_ != nullptr; }
    [[nodiscard]] const std::string& name() const { return name_; }
    [[nodiscard]] XPLMDataTypeID types() const { return types_; }

    /// Scalar read, picking the best accessor; 0 when missing.
    [[nodiscard]] double get() const {
        if (!ref_) return 0.0;
        if (types_ & xplmType_Double) return XPLMGetDatad(ref_);
        if (types_ & xplmType_Float) return XPLMGetDataf(ref_);
        if (types_ & xplmType_Int) return XPLMGetDatai(ref_);
        return 0.0;
    }
    [[nodiscard]] int geti() const { return ref_ ? XPLMGetDatai(ref_) : 0; }

    /// Float-array read into `out` (resized to the elements actually read).
    int get_floats(std::vector<float>& out, int max_count) const {
        out.assign(static_cast<std::size_t>(max_count), 0.0f);
        const int n = ref_ ? XPLMGetDatavf(ref_, out.data(), 0, max_count) : 0;
        out.resize(static_cast<std::size_t>(n > 0 ? n : 0));
        return n;
    }

private:
    std::string name_;
    XPLMDataRef ref_ = nullptr;
    XPLMDataTypeID types_ = 0;
};

} // namespace vrknob::xp
