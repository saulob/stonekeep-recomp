// The launcher's Save Editor page: one edition, one slot and one party member at a time, over SaveEdit and the slot backups.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "launcher/save_backup.h"
#include "launcher/save_edit.h"
#include "launcher/save_game.h"
#include "trg/launcher.h"

namespace sk {

class SaveEditorPage {
public:
    struct Places {
        std::function<std::filesystem::path(const std::string& version_id)> saves_dir;
        std::function<std::filesystem::path(const std::string& version_id)> install_dir;
        std::filesystem::path backups_root;
        std::function<std::string()> selected_version; // the edition shown first
        std::function<bool()> game_running;
        std::function<void(const std::string&)> log;
        std::function<bool(const std::filesystem::path&, uintmax_t)> has_room = save::HasRoomFor;
        std::function<void(const char* title)> browse_folder; // answers with ImportFrom
    };

    explicit SaveEditorPage(Places places);

    void Draw(trg::Ui& ui);
    bool dirty() const { return edit_ && edit_->dirty(); }
    std::string DirtyReason() const;
    // Offers the saves in a folder of another installation for import; nothing is written before the player confirms.
    void ImportFrom(const std::filesystem::path& folder);

private:
    struct Edition {
        std::string id;
        std::string name;
        std::filesystem::path saves_dir;
        bool writable = false;
    };
    enum class Pending { kNone, kEdition, kSlot };

    void Refresh();
    void LoadEditions();
    void LoadSlots();
    void LoadSelectedSave();
    void LoadBackups();
    void Log(const std::string& line) const;
    bool Editable() const;
    bool SlotWritable() const;
    std::filesystem::path BackupFolder() const;

    void SelectEdition(int index);
    void SelectSlot(int index);
    void ApplyChanges(trg::Ui& ui);
    void DiscardChanges(trg::Ui& ui);
    void RestoreSelectedBackup(trg::Ui& ui);
    void ConvertSelectedSlot(trg::Ui& ui);
    void ImportSelected(trg::Ui& ui);
    void ShowSlot(int number);

    void DrawSwitchPrompt(trg::Ui& ui);
    void DrawSelectors(trg::Ui& ui);
    void DrawFloor(trg::Ui& ui);
    void DrawActions(trg::Ui& ui);
    void DrawSummary(trg::Ui& ui);
    void DrawMember(trg::Ui& ui);
    void DrawApplyConfirm(trg::Ui& ui);
    void DrawRestore(trg::Ui& ui);
    void DrawRevision(trg::Ui& ui);
    void DrawImport(trg::Ui& ui);
    bool NumberControl(trg::Ui& ui, const char* id, int* value, save::Range range, bool changed, bool locked);

    Places places_;
    std::vector<Edition> editions_;
    int edition_ = -1;
    std::vector<save::SlotInfo> slots_;
    int slot_ = -1;
    std::optional<save::SaveEdit> edit_;
    std::string load_problem_;
    int member_ = 0;
    std::vector<save::SlotBackup> backups_;
    int backup_ = -1;
    Pending pending_ = Pending::kNone;
    int pending_target_ = -1;
    bool open_apply_ = false;
    bool open_restore_ = false;
    bool open_import_ = false;
    std::filesystem::path import_folder_;
    std::vector<save::SlotInfo> import_slots_;
    int import_pick_ = -1;
    int import_target_ = 0;
    int last_frame_ = -2;
};

} // namespace sk
