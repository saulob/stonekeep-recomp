#include "launcher/save_editor_page.h"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <system_error>
#include <utility>

#include "core/game_version.h"
#include "core/paths.h"
#include "core/ui_text.h"
#include "launcher/save_import.h"

namespace sk {
namespace {

using save::Attribute;
using save::Lock;
using save::Skill;

constexpr char kIntro[] =
    "Edits the original save files while the game is closed. Changes stay here until Apply Changes, and the whole slot is "
    "backed up before anything is written.";
constexpr char kAttributesHelp[] =
    "Levels 1 to 10. Each Health level also adds or removes 20 current and maximum HP, as in the game.";
constexpr char kSkillsHelp[] = "Levels 0 to 5, the range the game trains.";
constexpr char kHpHelp[] = "Current HP from 1 to the maximum; maximum HP up to 999.";
constexpr char kFloorHelp[] =
    "Moves the party to the main entrance of another floor when the save is loaded. The party, attributes, skills, HP and "
    "items stay as they are.";
constexpr char kFloorNotice[] =
    "Changing the floor can skip story events or affect progression. The slot is backed up first, and Restore Backup returns "
    "to the previous floor.";
constexpr char kFloorProgression[] = "Changing floors does not update story progression or quest objectives.";
constexpr char kFloorLocked[] = "The saved floor is not one the game has, so it is shown but not changed.";
constexpr char kReadOnlyEdition[] =
    "This edition's game has not been verified to use the same save format, so its saves are shown read-only.";
constexpr char kDirtyReason[] =
    "The Save Editor has unapplied changes. Use Apply Changes or Discard Changes on the Save Editor page first.";
constexpr char kOtherRevision[] =
    "This slot was saved by a localized release's own executable (save version 1.3). The game here loads version 1.05 "
    "saves, which hold the same data in the same layout. Convert to 1.05 changes only the version bytes, after backing up "
    "the slot.";
constexpr char kImportHelp[] =
    "Copies a save from the SAVEGAME folder of an original installation into a slot of this edition. The original files "
    "are only read; a save from a 1.3 executable is converted to 1.05.";
constexpr char kApplyPopup[] = "##save_editor_apply";
constexpr char kRestorePopup[] = "##save_editor_restore";
constexpr char kImportPopup[] = "##save_editor_import";
constexpr char kDot[] = "  \xC2\xB7  ";

const char* LockText(Lock lock) {
    switch (lock) {
    case Lock::kEffect: return "A potion or spell is changing this attribute. Edit it after the effect ends in the game.";
    case Lock::kOutOfRange: return "The saved value is outside the range the game uses, so it is shown but not changed.";
    case Lock::kNotAlive: return "This character has no HP left. The Save Editor does not bring characters back to life.";
    case Lock::kCompanionValues:
        return "This companion's combat values do not match its skills, so its skills are shown but not changed.";
    default: return nullptr;
    }
}

std::string MemberName(const save::GameInfo& info, int member) {
    const char* name = save::CharacterName(info.MemberType(member));
    return name ? name : "?";
}

std::string SlotLabel(const save::SlotInfo& slot) {
    std::string label = TrFormat("Slot %d", slot.number + 1);
    if (!slot.name.empty()) label += kDot + slot.name;
    return label;
}

std::string FloorLabel(int floor) {
    const char* file = save::FloorFile(floor);
    if (!file) return std::to_string(floor);
    std::string label = std::to_string(floor) + kDot + file;
    if (const char* area = save::FloorArea(floor)) label += kDot + std::string(Tr(area));
    return label;
}

const char* FloorState(const save::SaveEdit& edit, int floor) {
    if (floor == edit.persisted().Where().floor) return "current";
    return edit.FloorVisited(floor) ? "visited" : "not visited";
}

std::string FieldName(const save::Change& change) {
    switch (change.field) {
    case save::Field::kAttribute: return Tr(save::AttributeName(Attribute(change.index)));
    case save::Field::kSkill: return Tr(save::SkillName(Skill(change.index)));
    case save::Field::kHp: return Tr("Current HP");
    case save::Field::kMaxHp: return Tr("Max HP");
    case save::Field::kFloor: break;
    }
    return {};
}

const char* ReasonText(const std::string& reason) {
    if (reason == "edit") return "Before an edit";
    if (reason == "restore") return "Before a restore";
    if (reason == "convert") return "Before a conversion";
    if (reason == "import") return "Before an import";
    return "Backup";
}

void CenterNextPopup(float width) {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(width, viewport->Size.x * 0.9f), 0.0f), ImGuiCond_Always);
}

} // namespace

SaveEditorPage::SaveEditorPage(Places places) : places_(std::move(places)) {}

std::string SaveEditorPage::DirtyReason() const { return dirty() ? std::string(Tr(kDirtyReason)) : std::string(); }

void SaveEditorPage::Log(const std::string& line) const {
    if (places_.log) places_.log("save editor: " + line);
}

bool SaveEditorPage::Editable() const {
    return edit_ && edit_->persisted().revision() == save::SaveRevision::k105 && SlotWritable();
}

bool SaveEditorPage::SlotWritable() const {
    const bool running = places_.game_running && places_.game_running();
    return edition_ >= 0 && editions_[size_t(edition_)].writable && !running;
}

void SaveEditorPage::ImportFrom(const std::filesystem::path& folder) {
    import_folder_ = folder;
    import_slots_ = save::SlotsInFolder(folder);
    import_pick_ = import_slots_.empty() ? -1 : 0;
    import_target_ = import_pick_ >= 0 && import_slots_[0].number >= 0 ? import_slots_[0].number : 0;
    open_import_ = true;
}

void SaveEditorPage::ShowSlot(int number) {
    LoadSlots();
    for (size_t i = 0; i < slots_.size(); ++i)
        if (slots_[i].number == number) slot_ = int(i);
    LoadSelectedSave();
}

std::filesystem::path SaveEditorPage::BackupFolder() const {
    if (edition_ < 0 || slot_ < 0) return {};
    return save::BackupFolderFor(places_.backups_root, EditionFolder(editions_[size_t(edition_)].id),
                                 slots_[size_t(slot_)].folder_name);
}

void SaveEditorPage::Refresh() {
    const std::string edition_id = edition_ >= 0 ? editions_[size_t(edition_)].id
                                                 : (places_.selected_version ? places_.selected_version() : std::string());
    const int slot_number = slot_ >= 0 ? slots_[size_t(slot_)].number : -1;
    const int member = member_;
    LoadEditions();
    edition_ = editions_.empty() ? -1 : 0;
    for (size_t i = 0; i < editions_.size(); ++i)
        if (editions_[i].id == edition_id) edition_ = int(i);
    LoadSlots();
    for (size_t i = 0; i < slots_.size(); ++i)
        if (slots_[i].number == slot_number) slot_ = int(i);
    LoadSelectedSave();
    if (edit_ && edit_->persisted().Present(member)) member_ = member;
}

void SaveEditorPage::LoadEditions() {
    editions_.clear();
    for (const GameVersion& version : KnownVersions()) {
        if (!version.supported) continue;
        Edition edition;
        edition.id = version.id;
        edition.name = version.name;
        edition.saves_dir = places_.saves_dir(version.id);
        edition.writable = version.code_sha256 == save::kProvenExeSha256;
        std::error_code ec;
        const bool imported = places_.install_dir && std::filesystem::is_directory(places_.install_dir(version.id), ec);
        const bool saves = std::filesystem::is_directory(save::SlotRoot(edition.saves_dir), ec);
        if (imported || saves) editions_.push_back(std::move(edition));
    }
}

void SaveEditorPage::LoadSlots() {
    slots_ = edition_ >= 0 ? save::ListSlots(editions_[size_t(edition_)].saves_dir) : std::vector<save::SlotInfo>();
    slot_ = slots_.empty() ? -1 : 0;
}

void SaveEditorPage::LoadSelectedSave() {
    edit_.reset();
    load_problem_.clear();
    member_ = 0;
    if (slot_ >= 0) {
        const save::SlotInfo& slot = slots_[size_t(slot_)];
        save::SlotRef ref{EditionFolder(editions_[size_t(edition_)].id), slot.folder_name, slot.folder, BackupFolder()};
        edit_ = save::SaveEdit::Open(std::move(ref), &load_problem_);
        if (!edit_) Log(slot.folder_name + " of " + editions_[size_t(edition_)].id + " cannot be edited: " + load_problem_);
    }
    LoadBackups();
}

void SaveEditorPage::LoadBackups() {
    backups_ = slot_ >= 0 ? save::ListSlotBackups(BackupFolder()) : std::vector<save::SlotBackup>();
    backup_ = -1;
}

void SaveEditorPage::SelectEdition(int index) {
    if (index == edition_) return;
    if (dirty()) {
        pending_ = Pending::kEdition;
        pending_target_ = index;
        return;
    }
    edition_ = index;
    LoadSlots();
    LoadSelectedSave();
}

void SaveEditorPage::SelectSlot(int index) {
    if (index == slot_) return;
    if (dirty()) {
        pending_ = Pending::kSlot;
        pending_target_ = index;
        return;
    }
    slot_ = index;
    LoadSelectedSave();
}

void SaveEditorPage::ApplyChanges(trg::Ui& ui) {
    if (!edit_ || !Editable()) return;
    const std::vector<save::Change> changes = edit_->Changes();
    save::SaveEdit::Checks checks;
    checks.game_running = places_.game_running;
    checks.has_room = places_.has_room;
    const save::SaveEdit::Result result = edit_->Apply(checks);
    const std::string where = edit_->slot().edition + "/" + edit_->slot().slot;
    const std::string detail = edit_->detail();
    switch (result) {
    case save::SaveEdit::Result::kApplied:
        for (const save::Change& change : changes) {
            if (change.field == save::Field::kFloor) {
                const save::Location& at = edit_->persisted().Where();
                Log(where + " floor " + std::to_string(change.before) + " -> " + std::to_string(change.after) + " at x " +
                    std::to_string(at.x) + ", y " + std::to_string(at.y) + ", facing " + std::to_string(at.facing));
                continue;
            }
            Log(where + " " + MemberName(edit_->persisted(), change.member) + " field " + std::to_string(int(change.field)) + ":" +
                std::to_string(change.index) + " " + std::to_string(change.before) + " -> " + std::to_string(change.after));
        }
        if (edit_->last_backup()) Log(where + " backed up to " + PathToUtf8(edit_->last_backup()->folder));
        Refresh();
        ui.SetStatus(Tr("Changes applied. The slot was backed up first."), 5.0);
        return;
    case save::SaveEdit::Result::kNothingToApply: return;
    case save::SaveEdit::Result::kGameRunning: ui.SetStatus(Tr("Close the game before applying changes."), 6.0); break;
    case save::SaveEdit::Result::kInvalidHp: ui.SetStatus(Tr("The current HP cannot be higher than the maximum HP."), 6.0); break;
    case save::SaveEdit::Result::kInvalidFloor: ui.SetStatus(Tr("The chosen floor is not valid and was not saved."), 6.0); break;
    case save::SaveEdit::Result::kInvalidSave: ui.SetStatus(Tr("The changes are not valid and were not saved."), 6.0); break;
    case save::SaveEdit::Result::kMissing:
    case save::SaveEdit::Result::kStale:
        edit_->Discard();
        Refresh();
        ui.SetStatus(Tr("The save changed on disk since the Save Editor loaded it, so the changes were not written. The Save "
                        "Editor reloaded the save."),
                     10.0);
        break;
    case save::SaveEdit::Result::kNoSpace:
        ui.SetStatus(Tr("There is not enough free disk space for a backup; the save was not changed."), 8.0);
        break;
    case save::SaveEdit::Result::kBackupFailed: ui.SetStatus(Tr("Could not create a backup; the save was not changed."), 8.0); break;
    case save::SaveEdit::Result::kWriteFailed:
        ui.SetStatus(Tr("Could not write the save. The slot was backed up first; use Restore Backup if the game cannot load it."),
                     10.0);
        break;
    }
    Log(where + " not applied (" + std::to_string(int(result)) + "): " + detail);
}

void SaveEditorPage::DiscardChanges(trg::Ui& ui) {
    if (edit_) edit_->Discard();
    ui.SetStatus(Tr("Changes discarded."), 4.0);
}

void SaveEditorPage::RestoreSelectedBackup(trg::Ui& ui) {
    if (dirty() || slot_ < 0 || backup_ < 0 || backup_ >= int(backups_.size())) return;
    if (places_.game_running && places_.game_running()) {
        ui.SetStatus(Tr("Close the game before restoring a backup."), 6.0);
        return;
    }
    const save::SlotInfo& slot = slots_[size_t(slot_)];
    const save::SlotBackup& backup = backups_[size_t(backup_)];
    const std::optional<std::string> error =
        save::RestoreSlotBackup(backup, slot.folder, BackupFolder(), EditionFolder(editions_[size_t(edition_)].id),
                                slot.folder_name, save::ValidGameInfo);
    const std::string where = editions_[size_t(edition_)].id + "/" + slot.folder_name;
    if (error) {
        Log(where + " restore of " + backup.timestamp + " failed: " + *error);
        ui.SetStatus(Tr("Could not restore the backup. The log has the reason."), 8.0);
    } else {
        Log(where + " restored from " + PathToUtf8(backup.folder));
        ui.SetStatus(Tr("Backup restored. The slot was backed up first."), 5.0);
    }
    Refresh();
}

void SaveEditorPage::ConvertSelectedSlot(trg::Ui& ui) {
    if (dirty() || slot_ < 0 || !SlotWritable()) return;
    const save::SlotInfo& slot = slots_[size_t(slot_)];
    const std::string where = editions_[size_t(edition_)].id + "/" + slot.folder_name;
    const std::optional<std::string> error = save::ConvertSlot(slot.folder, save::SaveRevision::k105, BackupFolder(),
                                                               EditionFolder(editions_[size_t(edition_)].id), slot.folder_name);
    if (error) {
        Log(where + " conversion to 1.05 failed: " + *error);
        ui.SetStatus(Tr("Could not convert the save. The log has the reason."), 8.0);
    } else {
        Log(where + " converted to 1.05");
        ui.SetStatus(Tr("Save converted to version 1.05. The slot was backed up first."), 5.0);
    }
    Refresh();
}

void SaveEditorPage::ImportSelected(trg::Ui& ui) {
    if (dirty() || edition_ < 0 || import_pick_ < 0 || import_pick_ >= int(import_slots_.size())) return;
    if (!SlotWritable()) {
        ui.SetStatus(Tr("Close the game before importing a save."), 6.0);
        return;
    }
    const Edition& edition = editions_[size_t(edition_)];
    const save::SlotInfo& source = import_slots_[size_t(import_pick_)];
    const std::string target_name = save::SlotFolderName(import_target_);
    std::filesystem::path target = save::SlotRoot(edition.saves_dir) / target_name;
    for (const save::SlotInfo& slot : slots_)
        if (slot.number == import_target_) target = slot.folder;
    const std::string where = edition.id + "/" + target_name;
    std::error_code ec;
    if (std::filesystem::equivalent(source.folder, target, ec)) {
        ui.SetStatus(Tr("That save is already this slot."), 6.0);
        return;
    }
    const save::SlotImport inspected = save::InspectSlot(source.folder, save::SaveRevision::k105);
    std::optional<std::string> error = inspected.valid ? std::nullopt : std::optional<std::string>(inspected.problem);
    if (!error)
        error = save::CommitSlot(inspected, target, save::BackupFolderFor(places_.backups_root, EditionFolder(edition.id), target_name),
                                 EditionFolder(edition.id), target_name, "import");
    if (error) {
        Log(where + " import from " + PathToUtf8(source.folder) + " failed: " + *error);
        ui.SetStatus(Tr("Could not import the save. The log has the reason."), 8.0);
        return;
    }
    Log(where + " imported from " + PathToUtf8(source.folder) + " (version " + save::RevisionName(inspected.found) + ", " +
        std::to_string(inspected.converted) + " files converted)");
    ui.SetStatus(Tr("Save imported. The slot it replaced was backed up first."), 5.0);
    ShowSlot(import_target_);
}

void SaveEditorPage::Draw(trg::Ui& ui) {
    const int frame = ImGui::GetFrameCount();
    if (frame > last_frame_ + 1 && !dirty()) Refresh();
    last_frame_ = frame;

    ui.Help(kIntro);
    if (places_.game_running && places_.game_running())
        ui.StatusCard(trg::Status::kAttention, "The game is running", "Close Stonekeep to apply changes or restore a backup.");
    if (editions_.empty()) {
        ui.StatusCard(trg::Status::kAttention, "No game imported",
                      "Import the game on the Play page. Its saves appear here after you save in the game.");
        return;
    }
    DrawSwitchPrompt(ui);
    if (pending_ != Pending::kNone) return;
    DrawSelectors(ui);
    DrawImport(ui);
    if (slots_.empty()) {
        ui.StatusCard(trg::Status::kAttention, "No saves yet",
                      "Save a game in Stonekeep, or import a save from an original installation, then come back to edit it.");
        return;
    }
    DrawActions(ui);
    if (!edit_) {
        ui.StatusCard(trg::Status::kAttention, "This save cannot be edited",
                      "The file is not a save this editor recognizes, so nothing can be changed. Restore Backup is still "
                      "available.");
    } else {
        if (!editions_[size_t(edition_)].writable) ui.Help(kReadOnlyEdition);
        DrawRevision(ui);
        DrawSummary(ui);
        DrawMember(ui);
        DrawApplyConfirm(ui);
    }
    DrawRestore(ui);
}

void SaveEditorPage::DrawSwitchPrompt(trg::Ui& ui) {
    if (pending_ == Pending::kNone) return;
    const Pending kind = pending_;
    const int target = pending_target_;
    const auto go = [&] {
        if (kind == Pending::kEdition) SelectEdition(target);
        else SelectSlot(target);
    };
    ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().warn_dot);
    ImGui::TextWrapped("%s", Tr("You have unsaved changes. Apply them, discard them, or cancel."));
    ImGui::PopStyleColor();
    const float width = std::min(170.0f * ui.scale(), (ImGui::GetContentRegionAvail().x - 2 * ImGui::GetStyle().ItemSpacing.x) / 3);
    ImGui::BeginDisabled(!Editable());
    const bool apply = ui.AccentButton(Tr("Apply Changes..."), ImVec2(width, 0));
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool discard = ImGui::Button(Tr("Discard Changes"), ImVec2(width, 0));
    ImGui::SameLine();
    const bool cancel = ImGui::Button(Tr("Cancel"), ImVec2(width, 0));
    if (apply) {
        // Applying always goes through the list of changes; the switch is chosen again afterwards.
        pending_ = Pending::kNone;
        open_apply_ = true;
    } else if (discard) {
        pending_ = Pending::kNone;
        DiscardChanges(ui);
        go();
    } else if (cancel) {
        pending_ = Pending::kNone;
    }
}

void SaveEditorPage::DrawSelectors(trg::Ui& ui) {
    ui.Row("Game version", "Each edition keeps its own saves; they are never mixed.");
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::BeginCombo("##save_editor_edition", Tr(editions_[size_t(edition_)].name.c_str()))) {
        for (int i = 0; i < int(editions_.size()); ++i) {
            ImGui::PushID(i);
            if (ImGui::Selectable(Tr(editions_[size_t(i)].name.c_str()), i == edition_)) SelectEdition(i);
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (!slots_.empty()) {
        ui.Row("Save slot");
        ImGui::SetNextItemWidth(-FLT_MIN);
        const std::string shown = slot_ >= 0 ? SlotLabel(slots_[size_t(slot_)]) : std::string();
        if (ImGui::BeginCombo("##save_editor_slot", shown.c_str())) {
            for (int i = 0; i < int(slots_.size()); ++i) {
                ImGui::PushID(i);
                if (ImGui::Selectable(SlotLabel(slots_[size_t(i)]).c_str(), i == slot_)) SelectSlot(i);
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
    }
    if (edit_) {
        ui.Row("Character", "Drake and the companions in the saved party. The party itself is never changed.");
        ImGui::SetNextItemWidth(-FLT_MIN);
        const save::GameInfo& info = edit_->persisted();
        if (ImGui::BeginCombo("##save_editor_member", MemberName(info, member_).c_str())) {
            for (int member = 0; member < save::kPartySize; ++member) {
                if (!info.Present(member)) continue;
                ImGui::PushID(member);
                if (ImGui::Selectable(MemberName(info, member).c_str(), member == member_)) member_ = member;
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        DrawFloor(ui);
    }
    ui.EndRows();
    if (edit_) ui.Help(kFloorProgression);
}

void SaveEditorPage::DrawFloor(trg::Ui& ui) {
    const bool locked = !edit_->FloorEditable() || !Editable();
    const int saved = edit_->persisted().Where().floor;
    const int shown = edit_->Where().floor;
    ui.Row("Floor", edit_->FloorEditable() ? kFloorHelp : kFloorLocked);
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::BeginDisabled(locked);
    if (shown != saved) ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().accent);
    const bool open = ImGui::BeginCombo("##save_editor_floor", FloorLabel(shown).c_str());
    if (shown != saved) ImGui::PopStyleColor();
    if (open) {
        for (int floor : save::SelectableFloors()) {
            ImGui::PushID(floor);
            const std::string item = FloorLabel(floor) + kDot + Tr(FloorState(*edit_, floor));
            if (ImGui::Selectable(item.c_str(), floor == shown)) edit_->SetFloor(floor);
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
}

void SaveEditorPage::DrawActions(trg::Ui& ui) {
    const bool running = places_.game_running && places_.game_running();
    if (dirty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().warn_dot);
        ImGui::TextUnformatted(Tr("Unsaved changes"));
        ImGui::PopStyleColor();
    }
    const auto half = [] { return ImVec2((ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f, 0.0f); };
    ui.Row("Changes", "Nothing is written until Apply Changes, which lists every change and asks first.");
    ImGui::BeginDisabled(!dirty() || !Editable());
    const ImVec2 size = half();
    if (ui.AccentButton(Tr("Apply Changes..."), size)) open_apply_ = true;
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!dirty());
    if (ImGui::Button(Tr("Discard Changes"), size)) DiscardChanges(ui);
    ImGui::EndDisabled();

    ui.Row("Save slot files", "Reload Save reads the slot again. Restore Backup puts back an earlier copy of this slot.");
    const ImVec2 file_size = half();
    ImGui::BeginDisabled(dirty());
    if (ImGui::Button(Tr("Reload Save"), file_size)) {
        Refresh();
        ui.SetStatus(Tr("Save reloaded."), 3.0);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool writable = edition_ >= 0 && editions_[size_t(edition_)].writable;
    ImGui::BeginDisabled(dirty() || running || !writable);
    if (ImGui::Button(Tr("Restore Backup..."), file_size)) {
        LoadBackups();
        open_restore_ = true;
    }
    ImGui::EndDisabled();
    ui.EndRows();
}

void SaveEditorPage::DrawSummary(trg::Ui& ui) {
    const save::SlotInfo& slot = slots_[size_t(slot_)];
    const save::GameInfo& info = edit_->persisted();
    ui.Heading("Saved game");
    ui.Info("Save name", slot.name.empty() ? "-" : slot.name.c_str());
    ui.Info("Slot", (TrFormat("Slot %d", slot.number + 1) + " (" + slot.folder_name + ")").c_str());
    ui.Info("Saved", slot.modified.empty() ? "-" : slot.modified.c_str());
    ui.Info("Save version", save::RevisionName(info.revision()));
    std::string party;
    for (int member = 0; member < save::kPartySize; ++member)
        if (info.Present(member)) party += (party.empty() ? "" : ", ") + MemberName(info, member);
    ui.Info("Party", party.c_str());
    ui.Info("Backups", backups_.empty() ? Tr("None") : std::to_string(backups_.size()).c_str());
    ui.EndRows();
}

bool SaveEditorPage::NumberControl(trg::Ui& ui, const char* id, int* value, save::Range range, bool changed, bool locked) {
    if (locked) range = {std::min(range.min, *value), std::max(range.max, *value)};
    int shown = *value;
    const float height = ImGui::GetFrameHeight();
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float field = std::max(height, ImGui::GetContentRegionAvail().x - 2.0f * (height + spacing));
    ImGui::PushID(id);
    ImGui::BeginDisabled(locked);
    ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
    if (ImGui::Button("-", ImVec2(height, height))) shown = std::max(range.min, shown - 1);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(field);
    if (changed) ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().accent);
    ImGui::SliderInt("##value", &shown, range.min, range.max, "%d", ImGuiSliderFlags_AlwaysClamp);
    if (changed) ImGui::PopStyleColor();
    ImGui::SameLine();
    if (ImGui::Button("+", ImVec2(height, height))) shown = std::min(range.max, shown + 1);
    ImGui::PopItemFlag();
    ImGui::EndDisabled();
    ImGui::PopID();
    if (locked || shown == *value) return false;
    *value = shown;
    return true;
}

void SaveEditorPage::DrawMember(trg::Ui& ui) {
    const save::GameInfo& now = edit_->working();
    const save::GameInfo& before = edit_->persisted();
    const bool editable = Editable();
    const int member = member_;

    ui.Heading("Attributes");
    ui.Help(kAttributesHelp);
    for (Attribute attribute : save::kAttributes) {
        const Lock lock = edit_->AttributeLock(member, attribute);
        ui.Row(save::AttributeName(attribute), LockText(lock));
        int level = now.AttributeLevel(member, attribute);
        if (NumberControl(ui, save::AttributeName(attribute), &level, save::kAttributeRange,
                          level != before.AttributeLevel(member, attribute), lock != Lock::kNone || !editable))
            edit_->SetAttribute(member, attribute, level);
    }
    const Lock hp_lock = edit_->HpLock(member);
    ui.Row("Current HP", hp_lock == Lock::kNone ? kHpHelp : LockText(hp_lock));
    int hp = now.Hp(member);
    if (NumberControl(ui, "hp", &hp, {1, std::max(1, now.MaxHp(member))}, hp != before.Hp(member), hp_lock != Lock::kNone || !editable))
        edit_->SetHp(member, hp, now.MaxHp(member));
    ui.Row("Max HP", LockText(hp_lock));
    int max_hp = edit_->working().MaxHp(member);
    if (NumberControl(ui, "max_hp", &max_hp, {1, save::kMostHp}, max_hp != before.MaxHp(member), hp_lock != Lock::kNone || !editable))
        edit_->SetHp(member, edit_->working().Hp(member), max_hp);
    ui.EndRows();

    ui.Heading("Skills");
    ui.Help(kSkillsHelp);
    for (Skill skill : save::kSkillDisplayOrder) {
        const Lock lock = edit_->SkillLock(member, skill);
        ui.Row(save::SkillName(skill), LockText(lock));
        int level = edit_->working().SkillLevel(member, skill);
        if (NumberControl(ui, save::SkillName(skill), &level, save::kSkillRange, level != before.SkillLevel(member, skill),
                          lock != Lock::kNone || !editable))
            edit_->SetSkill(member, skill, level);
    }
    ui.EndRows();
}

void SaveEditorPage::DrawApplyConfirm(trg::Ui& ui) {
    if (open_apply_) {
        ImGui::OpenPopup(kApplyPopup);
        open_apply_ = false;
    }
    const float scale = ui.scale();
    CenterNextPopup(600.0f * scale);
    if (!ImGui::BeginPopupModal(kApplyPopup, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove)) return;
    ImGui::TextWrapped("%s", Tr("Apply these changes to the save?"));
    ImGui::Spacing();
    const std::vector<save::Change> changes = edit_ ? edit_->Changes() : std::vector<save::Change>();
    const float lines = float(std::max<size_t>(1, changes.size()));
    const float list_height = std::min(lines * ImGui::GetTextLineHeightWithSpacing(), 240.0f * scale);
    ImGui::BeginChild("##changes", ImVec2(0.0f, list_height));
    bool floor_changed = false;
    for (const save::Change& change : changes) {
        if (change.field == save::Field::kFloor) {
            floor_changed = true;
            ImGui::Text("%s: %s \xE2\x86\x92 %s", Tr("Floor"), FloorLabel(change.before).c_str(), FloorLabel(change.after).c_str());
            continue;
        }
        ImGui::Text("%s%s%s: %d \xE2\x86\x92 %d", MemberName(edit_->persisted(), change.member).c_str(), kDot,
                    FieldName(change).c_str(), change.before, change.after);
    }
    ImGui::EndChild();
    ImGui::Spacing();
    if (floor_changed) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().warn_dot);
        ImGui::TextWrapped("%s", Tr(kFloorNotice));
        ImGui::PopStyleColor();
        ImGui::Spacing();
    }
    ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().dim);
    ImGui::TextWrapped("%s", Tr("The whole slot is backed up first. Keep the game closed."));
    ImGui::PopStyleColor();
    ImGui::Spacing();
    const ImVec2 button(150.0f * scale, 0.0f);
    const bool apply = ui.AccentButton(Tr("Apply Changes"), button);
    ImGui::SameLine();
    const bool cancel = ImGui::Button(Tr("Cancel"), button) || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    if (apply || cancel) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    if (apply) ApplyChanges(ui);
}

void SaveEditorPage::DrawRestore(trg::Ui& ui) {
    if (open_restore_) {
        ImGui::OpenPopup(kRestorePopup);
        open_restore_ = false;
    }
    const float scale = ui.scale();
    CenterNextPopup(640.0f * scale);
    if (!ImGui::BeginPopupModal(kRestorePopup, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove)) return;
    ImGui::TextWrapped("%s", Tr("Restore a backup of this save slot"));
    ImGui::Spacing();
    if (backups_.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().dim);
        ImGui::TextWrapped("%s", Tr("No backups of this slot yet. The Save Editor makes one before every change it writes."));
        ImGui::PopStyleColor();
    } else {
        const float rows = float(std::min<size_t>(backups_.size(), 8));
        ImGui::BeginChild("##backups", ImVec2(0.0f, rows * ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().FramePadding.y * 2));
        for (int i = 0; i < int(backups_.size()); ++i) {
            const save::SlotBackup& backup = backups_[size_t(i)];
            const std::string label = backup.valid ? backup.when() + kDot + Tr(ReasonText(backup.reason))
                                                   : sk::PathToUtf8(backup.folder.filename()) + kDot + Tr("Damaged backup");
            ImGui::PushID(i);
            ImGui::BeginDisabled(!backup.valid);
            if (ImGui::Selectable(label.c_str(), i == backup_)) backup_ = i;
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndChild();
    }
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().dim);
    ImGui::TextWrapped("%s", Tr("Replace this save slot with the selected backup? The current slot is backed up first."));
    ImGui::PopStyleColor();
    ImGui::Spacing();
    const ImVec2 button(150.0f * scale, 0.0f);
    ImGui::BeginDisabled(backup_ < 0);
    const bool restore = ui.AccentButton(Tr("Restore"), button);
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool cancel = ImGui::Button(Tr("Cancel"), button) || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    if (restore || cancel) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    if (restore) RestoreSelectedBackup(ui);
}

void SaveEditorPage::DrawRevision(trg::Ui& ui) {
    if (edit_->persisted().revision() == save::SaveRevision::k105) return;
    ui.StatusCard(trg::Status::kAttention, "Saved by another version of the game", kOtherRevision);
    ImGui::BeginDisabled(dirty() || !SlotWritable());
    if (ui.AccentButton(Tr("Convert to 1.05"), ImVec2(std::min(220.0f * ui.scale(), ImGui::GetContentRegionAvail().x), 0)))
        ConvertSelectedSlot(ui);
    ImGui::EndDisabled();
    ImGui::Spacing();
}

void SaveEditorPage::DrawImport(trg::Ui& ui) {
    ui.Row("Original saves", kImportHelp);
    ImGui::BeginDisabled(dirty() || !SlotWritable() || !places_.browse_folder);
    if (ImGui::Button(Tr("Import Save..."), ImVec2(-FLT_MIN, 0))) places_.browse_folder("Select a SAVEGAME folder or a save slot");
    ImGui::EndDisabled();
    ui.EndRows();

    if (open_import_) {
        ImGui::OpenPopup(kImportPopup);
        open_import_ = false;
    }
    const float scale = ui.scale();
    CenterNextPopup(640.0f * scale);
    if (!ImGui::BeginPopupModal(kImportPopup, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove)) return;
    ImGui::TextWrapped("%s", Tr("Import a save from another installation"));
    ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().dim);
    ImGui::TextWrapped("%s", PathToUtf8(import_folder_).c_str());
    ImGui::PopStyleColor();
    ImGui::Spacing();
    if (import_slots_.empty()) {
        ImGui::TextWrapped("%s", Tr("No Stonekeep saves were found in this folder."));
    } else {
        const float rows = float(std::min<size_t>(import_slots_.size(), 8));
        ImGui::BeginChild("##import_slots", ImVec2(0.0f, rows * ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().FramePadding.y * 2));
        for (int i = 0; i < int(import_slots_.size()); ++i) {
            const save::SlotInfo& slot = import_slots_[size_t(i)];
            std::string label = slot.number >= 0 ? SlotLabel(slot) : (slot.name.empty() ? std::string("-") : slot.name);
            if (!slot.modified.empty()) label += kDot + slot.modified;
            ImGui::PushID(i);
            if (ImGui::Selectable(label.c_str(), i == import_pick_)) {
                import_pick_ = i;
                if (slot.number >= 0) import_target_ = slot.number;
            }
            ImGui::PopID();
        }
        ImGui::EndChild();
        ImGui::Spacing();
        ImGui::TextUnformatted(Tr("Into"));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-FLT_MIN);
        const auto target_label = [this](int number) {
            for (const save::SlotInfo& slot : slots_)
                if (slot.number == number) return SlotLabel(slot);
            return TrFormat("Slot %d", number + 1) + kDot + Tr("empty");
        };
        if (ImGui::BeginCombo("##import_target", target_label(import_target_).c_str())) {
            for (int number = 0; number < save::kSlotCount; ++number) {
                ImGui::PushID(number);
                if (ImGui::Selectable(target_label(number).c_str(), number == import_target_)) import_target_ = number;
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
    }
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().dim);
    ImGui::TextWrapped("%s", Tr("A save already in that slot is backed up first. Keep the game closed."));
    ImGui::PopStyleColor();
    ImGui::Spacing();
    const ImVec2 button(150.0f * scale, 0.0f);
    ImGui::BeginDisabled(import_pick_ < 0);
    const bool chosen = ui.AccentButton(Tr("Import"), button);
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool cancel = ImGui::Button(Tr("Cancel"), button) || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    if (chosen || cancel) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    if (chosen) ImportSelected(ui);
}

} // namespace sk
