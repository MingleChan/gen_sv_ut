#include "core/trial.hpp"
#include "core/project.hpp"
#include "core/sv_text.hpp"
#include "core/workbench.hpp"
#include "sim/sim.hpp"
#include "third_party/json.hpp"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
#ifdef _WIN32
#include <process.h>
#else
#include <csignal>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {
namespace fs = std::filesystem;
using namespace svut;
using J = nlohmann::json;
using std::string;
constexpr auto txn = "tb/env/dut_txn.sv";
constexpr auto protocol = "tb/env/dut_protocol.sv";
constexpr auto config = "ut_gui_config.json";

void require(bool ok, const string& why) {
    if (!ok) throw std::runtime_error(why);
}

struct Temp {
    fs::path root = fs::temp_directory_path() / ("svut-trial-" + std::to_string(std::random_device{}()));
    Temp() { require(fs::create_directory(root), "Cannot acquire test directory"); }
    ~Temp() { std::error_code error; fs::remove_all(root, error); }
};

void generate(const fs::path& cli, const fs::path& dut, const fs::path& root) {
#ifdef _WIN32
    const auto quote = [](const fs::path& path) { return L"\"" + path.wstring() + L"\""; };
    const auto code = _wspawnl(_P_WAIT, cli.c_str(), quote(cli).c_str(), L"-f", quote(dut).c_str(),
                               L"-o", quote(root).c_str(), static_cast<const wchar_t*>(nullptr));
    require(code == 0, "Generator failed");
#else
    const auto pid = fork();
    require(pid >= 0, "Cannot fork generator");
    if (!pid) {
        execl(cli.c_str(), cli.c_str(), "-f", dut.c_str(), "-o", root.c_str(), static_cast<char*>(nullptr));
        std::_Exit(127);
    }
    int status = 0;
    require(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0, "Generator failed");
#endif
}

void write(const fs::path& file, const string& data) {
    fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary);
    out << data;
    out.close();
    require(bool(out), "Cannot write " + sv::utf8(file));
}

string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    require(bool(in), "Cannot read " + sv::utf8(file));
    return {std::istreambuf_iterator<char>(in), {}};
}

auto snapshot(const fs::path& root) {
    std::map<fs::path, std::pair<string, fs::file_time_type>> result;
    for (const auto& item : fs::recursive_directory_iterator(root)) {
        auto& record = result[item.path().lexically_relative(root)];
        if (item.is_directory()) continue;
        record = {sha256_file(item.path()), item.last_write_time()};
    }
    return result;
}

J scan(const fs::path& root) {
    return J::parse(edit_project(root, {}).document);
}

void reject(const fs::path& root, const J& doc, const fs::path& dest, const string& why) {
    const auto before = fs::symlink_status(dest).type();
    try { prepare_trial(root, doc.dump(), dest); }
    catch (const std::exception& e) {
        require(string(e.what()).find(why) != string::npos, "Expected " + why + ", got " + e.what());
        require(fs::symlink_status(dest).type() == before, "Rejected trial changed the destination");
        return;
    }
    throw std::runtime_error("Expected rejection: " + why);
}

void verify_versions(const fs::path& root, const fs::path& dest, const J& doc) {
    const auto trial = prepare_trial(root, doc.dump(), dest);
    const auto copy = scan(dest);
    require(trial.source_revision == doc.at("_revision").get<string>() &&
            trial.source_revision == scan(root).at("_revision").get<string>(), "Wrong source revision");
    require(trial.draft_revision == copy.at("_revision").get<string>() && trial.draft_revision != trial.source_revision,
            "Draft revision differs from sync of the copy");
    require(!copy.at("gui").value("draft", false) && copy.at("gui").at("in_cond") == "valid_i",
            "Draft was not applied to the copy");
    require(read(dest / protocol).find("vif.mon_cb.valid_i") != string::npos, "SV handshake missing");
    require(!sim::source_fingerprint(dest / "sim", {"uvs", "-filelist", "../rtl/rtl.f",
            "-filelist", "../tb/tb.f"}).empty(), "Cannot resolve the copy's compile inputs");
}

void isolation(const fs::path& root, const fs::path& dest, const fs::path& rtl) {
    // First open: no persisted editor config, only the fields sent by Studio.
    const auto initial = scan(root);
    J compact{{"gui", initial.at("gui")}, {"_revision", initial.at("_revision").get<string>()}};
    compact["gui"]["in_cond"] = "valid_i";
    verify_versions(root, dest, compact);
    require(!fs::exists(root / config) && fs::exists(dest / config), "Config leaked to source");
    fs::remove_all(dest);
    // A similar name and a real parent traversal to a sibling are both safe.
    const auto sibling = root / "../project-trial";
    verify_versions(root, sibling, compact);
    fs::remove_all(sibling);

    auto disk = initial;
    auto& gui = disk["gui"];
    gui["stim"] = J::array({{{"sig", "data_a_i"}, {"typ", "fixed"}, {"val", "11"}}});
    gui["cases"] = J::array({{{"name", "old"}, {"kind", ""}, {"custom", J::array()}, {"rm_code", ""}}});
    EditRequest patch;
    patch.action = EditAction::patch;
    patch.document = disk.dump();
    patch.write = true;
    edit_project(root, patch);

    auto text = read(root / txn);
    const string marker = "constraint c_user_custom {";
    const auto position = text.find(marker);
    require(position != string::npos, "Missing user constraint block");
    text.insert(position + marker.size(), "\n        data_b_i == 7;  // handwritten");
    write(root / txn, text);
    write(root / "tb/env/nested/user.svh", "// keep CRLF\r\n");
    write(root / "sim/log/last.log", "data_a_i == 33;\n");
    write(root / "history/previous.json", R"({"data_a_i":33})");
    write(root / "sim/uvsim", "old executable");
    write(root / "sim/.uvs-key", "old cache");
    write(root / "sim/cov/old.cdb", "old coverage");
    write(root / "sim/wave/huge.usdb", "");
    fs::resize_file(root / "sim/wave/huge.usdb", 20 * 1024 * 1024);
    write(root / ".ut-backup-old/tb/secret.sv", "old backup");
    write(root / "rtl/dump.vcd", "old wave");
    write(root / "rtl/lib/files.f", "+define+TRIAL\nlocal.sv\n");
    write(root / "rtl/lib/local.sv", "module local_rtl; endmodule\n");
    write(root / "rtl/rtl.f", read(root / "rtl/rtl.f") + "\n-F ../rtl/lib/files.f\n");
    write(root / "tb/sva/extra.svh", "// external assertion\n");

    auto doc = scan(root);
    auto& draft = doc["gui"];
    draft["draft"] = true;
    draft["in_cond"] = "valid_i";
    draft["run"] = {{"case", "tc_new"}, {"seed", "807"}, {"txn_num", "9"}};
    draft["cases"][0] = {{"name", "new"}, {"kind", ""}, {"custom", J::array()}, {"rm_code", ""}};
    for (auto& row : draft["stim"]) if (row.at("sig") == "data_a_i") row["val"] = "22";
    const auto before = snapshot(root);
    const auto rtl_before = sha256_file(rtl);
    verify_versions(root, dest, doc);
    const auto applied = read(dest / txn);
    require(applied.find("data_a_i == 22;") != string::npos && applied.find("data_a_i == 11;") == string::npos &&
            applied.find("data_b_i == 7;  // handwritten") != string::npos, "Wrong constraint merge");
    require(read(root / txn).find("data_a_i == 11;") != string::npos &&
            read(root / "sim/log/last.log") == "data_a_i == 33;\n", "Wrong disk or history value");
    require(scan(dest).at("gui").at("run") == draft.at("run"), "Wrong run options");
    require(fs::exists(dest / "tb/tests/tc_new.sv") && !fs::exists(dest / "tb/tests/tc_old.sv") &&
            fs::exists(root / "tb/tests/tc_old.sv"), "Lost testcase addition or deletion");
    for (const auto key : {state_file, "rtl/rtl.f", "rtl/lib/files.f", "rtl/lib/local.sv", "tb/tb.f",
                           "sim/Makefile", "tb/env/nested/user.svh", "tb/sva/extra.svh", "tb/tb_top.sv"})
        require(read(dest / key) == read(root / key) && !fs::equivalent(dest / key, root / key),
                "Not an independent byte copy: " + string(key));
    require(!fs::exists(dest / "rtl" / rtl.filename()) &&
            !fs::exists(dest / "rtl/dump.vcd") && !fs::exists(dest / "history"), "Leaked inputs or history");
    for (const auto& item : fs::directory_iterator(dest))
        require(!sv::utf8(item.path().filename()).starts_with(".ut-backup-"), "Copied a backup");
    for (const auto& item : fs::directory_iterator(dest / "sim"))
        require(item.path().filename() == "Makefile", "Reused simulation output");
    write(dest / "sim/log/last.log", "trial failed");
    write(dest / "tb/env/nested/user.svh", "trial change");
    fs::remove_all(dest);
    require(snapshot(root) == before && sha256_file(rtl) == rtl_before, "Changed original project or RTL");
    std::cout << "I06 compact/full sync revisions match, disk=11 draft=22 history=33, handwritten=7, "
                 "case +/- and isolated cleanup passed\n";
}

#ifndef _WIN32
void failed_write(const fs::path& root, const J& doc, const fs::path& dest) {
    // A real write failure inside ProjectTree's private staging directory.
    const auto before = snapshot(dest.parent_path());
    const auto pid = fork();
    require(pid >= 0, "Cannot fork write failure test");
    if (!pid) {
        const rlimit limit{1024, 1024};
        if (std::signal(SIGXFSZ, SIG_IGN) == SIG_ERR || setrlimit(RLIMIT_FSIZE, &limit)) std::_Exit(2);
        try { reject(root, doc, dest, "Cannot write"); }
        catch (...) { std::_Exit(3); }
        std::_Exit(0);
    }
    int status = 0;
    require(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0,
            "Expected staged write error");
    require(snapshot(dest.parent_path()) == before, "Staged write left debris");
    std::cout << "I06 staged write failure (RLIMIT_FSIZE) rolled back\n";
}
#endif

void failures(const fs::path& root, const fs::path& dest, const fs::path& rtl) {
    const auto doc = scan(root);
    const auto before = snapshot(root);
    const auto parent = dest.parent_path();
    reject(root, doc, root, "outside");
    reject(root, doc, root / "tb/env/nested/trial", "outside");
    reject(root, doc, root / "tb/../sim/trial", "outside");
    reject(root, doc, root.parent_path(), "outside");
    reject(root, doc, parent / "missing/../trial", "outside");
    require(!fs::exists(parent / "trial"), "Normalized away a missing component");
    fs::create_directory(parent / "empty");
    reject(root, doc, parent / "empty", "outside");
    require(fs::is_empty(parent / "empty"), "Reused an existing empty directory");
    write(parent / "occupied/keep", "sentinel");
    reject(root, doc, parent / "occupied", "outside");
    require(read(parent / "occupied/keep") == "sentinel", "Overwrote an existing directory");
    auto bad = doc;
    for (auto& row : bad["gui"]["stim"]) if (row.at("sig") == "data_b_i") row["val"] = "8";
    reject(root, bad, dest, "Handwritten constraint");
    bad = doc;
    bad["gui"]["cases"][0]["name"] = "../../escape";
    reject(root, bad, dest, "Invalid case name");
    fs::create_directory(root / ".ut-write-lock");
    reject(root, doc, dest, "write lock");
    fs::remove(root / ".ut-write-lock");
    require(snapshot(root) == before, "Failed request touched the source");
#ifndef _WIN32
    failed_write(root, doc, dest);
    fs::create_directory_symlink(root, parent / "alias");
    reject(parent / "alias", doc, dest, "link");
    reject(root, doc, parent / "alias/tb/env/trial", "link");
    reject(root, doc, parent / "alias/../trial", "link");
    fs::create_directory_symlink(parent / "empty", parent / "link-out");
    reject(root, doc, parent / "link-out/trial", "link");
    require(fs::is_empty(parent / "empty"), "Wrote through an external parent link");
    fs::create_directory_symlink(parent / "absent", dest);
    reject(root, doc, dest, "link");
    fs::remove(dest);
    fs::create_symlink(rtl, root / "rtl/escape.sv");
    reject(root, doc, dest, "link");
    fs::remove(root / "rtl/escape.sv");
    fs::create_directory_symlink(parent, root / "tb/sva/nested");
    reject(root, doc, dest, "link");
    fs::remove(root / "tb/sva/nested");
    fs::create_symlink(parent / "missing", root / "tb/env/nested/dangling.svh");
    reject(root, doc, dest, "link");
    fs::remove(root / "tb/env/nested/dangling.svh");
    // A link to identical bytes must still be rejected, including direct inputs
    // outside the two directories scanned by the workbench.
    for (const auto key : {"sim/Makefile", "rtl/rtl.f", "tb/tb.f", "tb/tb_top.sv", config, state_file}) {
        fs::rename(root / key, parent / "original");
        fs::create_symlink(parent / "original", root / key);
        reject(root, doc, dest, "Unsafe link");
        fs::remove(root / key);
        fs::rename(parent / "original", root / key);
    }
    fs::rename(root / "sim", root / "actual-sim");
    fs::create_directory_symlink(root / "actual-sim", root / "sim");
    reject(root, doc, dest, "link");
    fs::remove(root / "sim");
    fs::rename(root / "actual-sim", root / "sim");
    require(snapshot(root) == before, "Rejection through links modified the project");
    fs::create_symlink(rtl, parent / "alias.sv");
    const auto list = read(root / "rtl/rtl.f");
    write(root / "rtl/rtl.f", list + "\n\"" + sv::utf8(parent / "alias.sv") + "\"\n");
    reject(root, doc, dest, "unsafe external RTL");
    write(root / "rtl/rtl.f", list);
    require(!fs::exists(root.parent_path() / "trial") && !fs::exists(root / "tb/env/trial"), "Escaped through link");
    std::cout << "I06 link rejection passed for roots, ancestors, dangling links, TB, RTL and external source\n";
#else
    (void)rtl;
#endif
    const auto tb = read(root / "tb/tb.f");
    write(root / "tb/tb.f", tb + "\n../../outside.sv\n");
    reject(root, doc, dest, "escapes");
    write(root / "tb/tb.f", tb);
    const auto nested = root / "rtl/lib/files.f";
    const auto original = read(nested);
    write(nested, "-F files.f\n");
    reject(root, doc, dest, "cycle");
    write(nested, "../../../escape.sv\n");
    reject(root, doc, dest, "escapes");
    write(nested, original);
    const auto make = read(root / "sim/Makefile");
    write(root / "sim/Makefile", make + "\nLOG_DIR := ../../outside\n");
    reject(root, doc, dest, "Modified trial driver");
    write(root / "sim/Makefile", make);
    const auto file = root / "rtl/large.sv";
    write(file, "");
    fs::resize_file(file, 17 * 1024 * 1024);
    reject(root, doc, dest, "input limit");
    fs::remove(file);
    write(root / protocol, read(root / protocol) + "// independent edit\n");
    const auto changed = snapshot(root);
    reject(root, doc, dest, "Stale document");
    require(snapshot(root) == changed, "Discarded a concurrent change");
    std::cout << "I06 protected stimulus, invalid name, destination, traversal, lock, size and stale guards passed\n";
}

void shared_model(const fs::path& root, const fs::path& dest) {
    write(root / "tb/tests/shared.sv", R"sv(
class shared_rm extends dut_rm_pipe #(3);
    virtual function void calc_pipe_expected(dut_txn t, int i, ref dut_txn e);
        e.check_result_o = 1'b1;
    endfunction
endclass
class common_test extends base_test;
    virtual function void build();
        shared_rm rm;
        super.build();
        env.add_rm(rm, '{"ALU"});
    endfunction
endclass
class tc_one extends common_test;
    `DUT_REGISTER_TEST(tc_one)
endclass
class tc_two extends common_test;
    `DUT_REGISTER_TEST(tc_two)
endclass
)sv");
    auto doc = scan(root);
    for (auto& row : doc["gui"]["cases"]) {
        if (row["name"] != "tc_one") continue;
        require(row.at("meta").at("rm_shared") == true, "Missing shared ownership");
        auto& body = row.at("rm_code").get_ref<string&>();
        body.replace(body.find("1'b1"), 4, "1'b0");
    }
    const auto before = snapshot(root);
    reject(root, doc, dest, "Shared RM confirmation required");
    require(snapshot(root) == before, "Shared RM modified without review");
    std::cout << "I06 unconfirmed shared RM change rejected\n";
}
} // namespace

int main(int argc, char** argv) try {
    require(argc == 3, "usage: trial_test SVUT demo_alu.sv");
    Temp temp;
    const auto root = temp.root / "source/project";
    const auto dest = temp.root / sv::path_from_utf8("trial area/多层/副本");
    const auto rtl = temp.root / "external rtl/demo_alu.sv";
    fs::create_directories(rtl.parent_path());
    fs::create_directories(dest.parent_path());
    fs::copy_file(fs::absolute(argv[2]), rtl);
    generate(fs::absolute(argv[1]), rtl, root);
    isolation(root, dest, rtl);
    failures(root, dest, rtl);
    shared_model(root, dest);
    return 0;
} catch (const std::exception& e) {
    std::cerr << "I06 failure: " << e.what() << '\n';
    return 1;
}
