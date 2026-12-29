#include "core/transaction.hpp"

#include <filesystem>
#ifdef __unix__
#include <cstdlib>
#include <sys/wait.h>
#include <unistd.h>
#endif
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using svut::ProjectTree;
using std::string;

void require(bool condition, const string& why) {
    if (!condition) throw std::runtime_error(why);
}

template<class Run>
void rejects(Run run, const string& reason) {
    try { run(); }
    catch (const std::exception& e) {
        require(string(e.what()).find(reason) != string::npos, e.what());
        return;
    }
    throw std::runtime_error("Expected rejection: " + reason);
}

struct Temp {
    fs::path root = fs::temp_directory_path() / ("svut-test-" + std::to_string(std::random_device{}()));
    Temp() { require(fs::create_directory(root), "Already exists"); }
    ~Temp() { std::error_code ec; fs::remove_all(root, ec); }
};

struct Snapshot {
    std::map<fs::path, std::pair<string, fs::file_time_type>> files;
    explicit Snapshot(const fs::path& root) {
        for (const auto& item : fs::recursive_directory_iterator(root)) {
            auto& record = files[item.path().lexically_relative(root)];
            if (item.is_directory()) continue;
            std::ifstream in(item.path(), std::ios::binary);
            record.first.assign(std::istreambuf_iterator<char>(in), {});
            record.second = item.last_write_time();
        }
    }
};

void inject(const fs::path& root) {
    std::ofstream(root / "a", std::ios::binary) << "A\r\n";
    std::ofstream(root / "b") << "B";
    std::ofstream(root / svut::state_file) << "before";
    std::ofstream(root / "unrelated") << "unchanged";
    const Snapshot initial(root);
    ProjectTree plan(root);
    plan.set("a", "changed");
    plan.set("b", std::nullopt);
    plan.set("new/dir/file", "new");
    plan.set(svut::state_file, "after");
    int faults = 0;
    for (bool backup : {false, true}) {
        for (int n = 0; n < 14; ++n) {
            int i = 0;
            rejects([&] {
                plan.commit(backup, [&](auto, const auto&) {
                    if (i++ == n) throw std::runtime_error("injected");
                });
            }, "injected");
            require(Snapshot(root).files == initial.files, "Incomplete rollback at " + std::to_string(n));
            ++faults;
        }
    }
    string last;
    auto saved = plan.commit(true, [&](auto step, const auto& key) {
        if (step == "done") last = key;
    });
    require(last == svut::state_file, "State must be last");
    const Snapshot backup(saved);
    for (auto name : {"a", "b", svut::state_file})
        require(backup.files.at(name) == initial.files.at(name), "Incorrect backup");
    require(!fs::exists(root / "b") && ProjectTree(root).text("new/dir/file") == "new", "Incorrect change");
    std::cout << faults << " injected errors restored original bytes and file timestamps\n";
}

#ifdef __unix__
// Leave no opportunity for destructors or exception rollback in the writer.
// A surviving lock must prevent a second writer from obscuring the evidence.
void interrupted(bool backup, std::string_view point) {
    Temp temp;
    const auto& root = temp.root;
    std::ofstream(root / "a.sv") << "original";
    std::ofstream(root / svut::state_file) << "previous";
    const auto pid = fork();
    require(pid >= 0, "Cannot fork test writer");
    if (pid == 0) {
        try {
            ProjectTree writer(root);
            writer.set("a.sv", "replacement");
            writer.set(svut::state_file, "updated");
            writer.commit(backup, [&](auto step, const auto& key) {
                if (step == point && key == "a.sv") std::_Exit(87);
            });
        } catch (...) { std::_Exit(88); }
        std::_Exit(89);
    }
    int status = 0;
    require(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 87,
            "Interrupted writer missed checkpoint " + string(point));
    const auto lock = root / ".ut-write-lock";
    require(fs::is_directory(lock), "Interrupted writer lost its lock");
    ProjectTree retry(root);
    require(retry.text(svut::state_file) == "previous", "State advanced before publication");
    if (point == "install" || point == "done") {
        auto originals = lock / "old";
        if (backup) {
            originals.clear();
            for (const auto& entry : fs::directory_iterator(root))
                if (entry.path().filename().string().starts_with(".ut-backup-")) originals = entry.path();
        }
        require(!originals.empty() && ProjectTree(originals).text("a.sv") == "original",
                "Original missing from recovery directory");
        require(point == "install" ? !retry.text("a.sv") : retry.text("a.sv") == "replacement",
                "Unexpected intermediate file");
    } else require(retry.text("a.sv") == "original", "Original changed during staging");
    const Snapshot evidence(root);
    retry.set("a.sv", "another change");
    rejects([&] { retry.commit(); }, "busy");
    require(Snapshot(root).files == evidence.files, "Retry changed interrupted write");
}
#endif

void races(const fs::path& root) {
    fs::create_directories(root / "tb/tests/sub");
    ProjectTree workbench(root);
    require(workbench.track_sources().empty(), "Unexpected initial SV files");
    workbench.set("ut_gui_config.json", "{}");
    rejects([&] {
        workbench.commit(true, [&](auto step, const auto&) {
            if (step == "stage") std::ofstream(root / "tb/tests/sub/new.svh") << "class c; endclass";
        });
    }, "SV source set changed");
    require(!fs::exists(root / "ut_gui_config.json") && ProjectTree(root).track_sources().size()==1,
            "Concurrent source addition lost or stale workbench config committed");
    for (const string key : {"../outside", "/absolute", "folder/../a", "a\\b", ".ut-backup-old/file",
                             ".ut-state.json/f", ".ut-write-lock/old", "a//b", ".", ""})
        rejects([&] { ProjectTree(root).set(key, "x"); }, key.starts_with(".ut-") ? "Reserved" : "Unsafe");
    ProjectTree stale(root);
    stale.set("a", "replacement");
    stale.text("unrelated");
    std::ofstream(root / "unrelated") << "edited";
    rejects([&] { stale.commit(); }, "changed");
    ProjectTree tree(root);
    tree.set("a", "first");
    tree.set("z", "second");
    rejects([&] {
        tree.commit(true, [&](auto step, const auto& key) {
            if (step == "stage" && key == "a")
                std::ofstream(root / ".ut-write-lock/new/a") << "already staged";
        });
    }, "Cannot stage");
    require(ProjectTree(root).text("a") == "changed", "Staging collision modified project");
    fs::create_directory(root / ".ut-write-lock");
    rejects([&] { tree.commit(); }, "busy");
    require(fs::remove(root / ".ut-write-lock"), "Removed another writer's lock");
    rejects([&] {
        tree.commit(true, [&](auto step, const auto& key) {
            if (step == "replace" && key == "z") std::ofstream(root / "z") << "concurrent";
        });
    }, "changed");
    require(ProjectTree(root).text("z") == "concurrent" && ProjectTree(root).text("a") == "changed",
            "Concurrent write lost");
    ProjectTree conflict(root);
    conflict.set("a", "new");
    rejects([&] {
        conflict.commit(true, [&](auto step, const auto&) {
            if (step == "install") std::ofstream(root / "a") << "external";
        });
    }, "Rollback incomplete");
    require(ProjectTree(root).text("a") == "external", "Rollback overwrote external change");
    bool found = false;
    for (const auto& entry : fs::directory_iterator(root))
        if (entry.path().filename().string().starts_with(".ut-backup-") &&
            ProjectTree(entry.path()).text("a") == "changed") found = true;
    require(found, "No recovery copy after rollback conflict");
}
} // namespace

int main() try {
    Temp temp;
    ProjectTree fresh(temp.root / "fresh");
    fresh.set("one", "first");
    fresh.set("two", "second");
    rejects([&] {
        fresh.commit(true, [](auto, const auto& key) {
            if (key == "two") throw std::runtime_error("staging error");
        });
    }, "staging error");
    require(fs::is_empty(temp.root), "Staging files leaked");
    // A fresh create's external-dependency gate must run after staging and
    // before any output publication. The same plan can be explicitly retried.
    int publishChecks=0;
    rejects([&] {
        fresh.commit(true,[&](auto phase,const auto&) {
            if(phase=="publish") {
                ++publishChecks;
                require(!fs::exists(fresh.root()),"Output was published before dependency check");
                throw std::runtime_error("external proof stale");
            }
        });
    },"external proof stale");
    require(publishChecks==1&&fs::is_empty(temp.root),"Rejected publish leaked output or staging");
    std::cout<<"External dependency publish gate rejected before output; staging removed\n";

    inject(temp.root);
    races(temp.root);
#ifdef __unix__
    for (bool backup : {false, true})
        for (auto step : {"stage", "replace", "install", "done"}) interrupted(backup, step);
    std::cout << "8 abrupt exits retained originals and blocked a subsequent writer\n";
#endif
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
