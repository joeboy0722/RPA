#ifndef RPA_STUDIO_UNDO_H
#define RPA_STUDIO_UNDO_H

/*
 * studio_undo.h — 工作流文件快照式 Undo / Redo 堆疊（上限 100 步）
 */

#include "studio_document.h"

#include <string>
#include <vector>

namespace rpa::studio {

class UndoStack {
public:
    static constexpr size_t kMaxSteps = 100;

    void Clear() {
        undo_stack_.clear();
        redo_stack_.clear();
    }

    /* 在修改文件前推入當前快照（若與頂端相同則忽略） */
    void PushSnapshot(const StudioDocument& doc) {
        std::string snap = doc.SerializeToJson(true);
        if (!undo_stack_.empty() && undo_stack_.back() == snap) {
            return;
        }
        undo_stack_.push_back(std::move(snap));
        if (undo_stack_.size() > kMaxSteps) {
            undo_stack_.erase(undo_stack_.begin());
        }
        redo_stack_.clear();
    }

    bool CanUndo() const noexcept { return !undo_stack_.empty(); }
    bool CanRedo() const noexcept { return !redo_stack_.empty(); }

    bool Undo(StudioDocument& doc, const NodeCatalog& catalog) {
        if (undo_stack_.empty()) return false;
        std::string cur = doc.SerializeToJson(true);
        std::string prev = std::move(undo_stack_.back());
        undo_stack_.pop_back();
        if (doc.LoadFromJson(prev, catalog)) {
            redo_stack_.push_back(std::move(cur));
            return true;
        }
        return false;
    }

    bool Redo(StudioDocument& doc, const NodeCatalog& catalog) {
        if (redo_stack_.empty()) return false;
        std::string cur = doc.SerializeToJson(true);
        std::string nxt = std::move(redo_stack_.back());
        redo_stack_.pop_back();
        if (doc.LoadFromJson(nxt, catalog)) {
            undo_stack_.push_back(std::move(cur));
            return true;
        }
        return false;
    }

private:
    std::vector<std::string> undo_stack_;
    std::vector<std::string> redo_stack_;
};

} /* namespace rpa::studio */

#endif /* RPA_STUDIO_UNDO_H */
