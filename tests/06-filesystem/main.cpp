#include "testkernel.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <system_error>
#include <vector>

#include <circle/timer.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

namespace fs = std::filesystem;

// Minimal recursive removal helper because the standard remove_all relies on
// POSIX openat/fdopendir which aren't fully supported in this environment
// currently.
uintmax_t remove_all_manual(fs::path const &p)
{
    if (!fs::exists(p))
        return 0;
    uintmax_t count = 0;
    if (fs::is_directory(p))
    {
        for (auto const &entry : fs::directory_iterator(p))
        {
            count += remove_all_manual(entry.path());
        }
    }
    if (fs::remove(p))
        count++;
    return count;
}

int main(void)
{
    return CTestKernel::RunTests("06-filesystem");
}

TEST_CASE("Path manipulation")
{
    fs::path const p1 = "/usr/bin/clang";
    REQUIRE(p1.string() == "/usr/bin/clang");
    REQUIRE(p1.parent_path().string() == "/usr/bin");
    REQUIRE(p1.filename().string() == "clang");
    REQUIRE(p1.extension().string() == "");

    fs::path const p2 = "test.txt";
    REQUIRE(p2.extension().string() == ".txt");
    REQUIRE(p2.stem().string() == "test");

    fs::path p3 = "/tmp";
    p3 /= "subdir";
    p3 /= "file.dat";
    REQUIRE(p3.string() == "/tmp/subdir/file.dat");
}

TEST_CASE("Directory operations")
{
    fs::path const test_dir = "fs_test_dir";

    try
    {
        if (fs::exists(test_dir))
        {
            MESSAGE("Cleaning up existing test_dir");
            remove_all_manual(test_dir);
        }

        REQUIRE_FALSE(fs::exists(test_dir));

        MESSAGE("Creating test_dir");
        REQUIRE(fs::create_directory(test_dir));
        REQUIRE(fs::exists(test_dir));
        REQUIRE(fs::is_directory(test_dir));

        fs::path const nested_dir = test_dir / "a" / "b" / "c";
        MESSAGE("Creating nested_dir: " << nested_dir.string());
        REQUIRE(fs::create_directories(nested_dir));
        REQUIRE(fs::exists(nested_dir));
        REQUIRE(fs::is_directory(nested_dir));

        MESSAGE("Removing leaf directory: " << nested_dir.string());
        REQUIRE(fs::remove(nested_dir));
        REQUIRE_FALSE(fs::exists(nested_dir));

        MESSAGE("Testing manual recursive removal on test_dir");
        uintmax_t const removed = remove_all_manual(test_dir);
        MESSAGE("Removed " << removed << " entries");

        REQUIRE_FALSE(fs::exists(test_dir));
    }
    catch (std::exception const &e)
    {
        FAIL("Exception in Directory operations: " << e.what());
    }
}

TEST_CASE("File operations")
{
    fs::path const test_file = "fs_test_file.txt";

    try
    {
        if (fs::exists(test_file))
        {
            fs::remove(test_file);
        }

        MESSAGE("Writing to file: " << test_file.string());
        {
            std::ofstream ofs(test_file.string());
            ofs << "Hello, Filesystem!";
            ofs.close();
        }

        REQUIRE(fs::exists(test_file));
        REQUIRE(fs::is_regular_file(test_file));
        REQUIRE(fs::file_size(test_file) == 18);

        // Copy file is tricky if we don't have a reliable underlying copy.
        // We'll test rename which is simpler and implemented.
        fs::path const moved_file = "fs_test_file_moved.txt";
        if (fs::exists(moved_file))
        {
            fs::remove(moved_file);
        }

        MESSAGE("Renaming file");
        fs::rename(test_file, moved_file);
        REQUIRE_FALSE(fs::exists(test_file));
        REQUIRE(fs::exists(moved_file));

        MESSAGE("Cleaning up files");
        fs::remove(moved_file);
        REQUIRE_FALSE(fs::exists(moved_file));
    }
    catch (std::exception const &e)
    {
        FAIL("Exception in File operations: " << e.what());
    }
}

TEST_CASE("Directory iteration")
{
    fs::path const iter_dir = "iter_test";

    try
    {
        if (fs::exists(iter_dir))
        {
            remove_all_manual(iter_dir);
        }
        fs::create_directory(iter_dir);

        std::vector<fs::path> const test_files = {
            iter_dir / "f1.txt", iter_dir / "f2.txt", iter_dir / "f3.dat"};

        for (auto const &f : test_files)
        {
            std::ofstream ofs(f.string());
            ofs << "content";
            ofs.close();
        }

        fs::create_directory(iter_dir / "subdir");
        std::ofstream ofs_sub((iter_dir / "subdir" / "subf.txt").string());
        ofs_sub << "subcontent";
        ofs_sub.close();

        MESSAGE("Testing directory_iterator on " << iter_dir.string());
        int count = 0;
        for (auto const &entry : fs::directory_iterator(iter_dir))
        {
            MESSAGE("Found: " << entry.path().string());
            count++;
        }
        REQUIRE(count == 4);

        MESSAGE("Testing recursive_directory_iterator on "
                << iter_dir.string());
        int rec_count = 0;
        for (auto const &entry : fs::recursive_directory_iterator(iter_dir))
        {
            MESSAGE("Found (rec): " << entry.path().string());
            rec_count++;
        }
        REQUIRE(rec_count == 5);

        MESSAGE("Final cleanup");
        remove_all_manual(iter_dir);
        REQUIRE_FALSE(fs::exists(iter_dir));
    }
    catch (std::exception const &e)
    {
        FAIL("Exception in Directory iteration: " << e.what());
    }
}

TEST_CASE("lseek and fseeko offset handling")
{
    fs::path const test_file = "lseek_test_file.txt";

    try
    {
        if (fs::exists(test_file))
        {
            fs::remove(test_file);
        }

        {
            std::ofstream ofs(test_file.string(), std::ios::binary);
            ofs << "0123456789ABCDEF";
            ofs.close();
        }

        REQUIRE(fs::exists(test_file));
        REQUIRE(fs::file_size(test_file) == 16);

        int const fd = open(test_file.c_str(), O_RDONLY);
        REQUIRE(fd >= 0);

        // Basic SEEK_SET, SEEK_CUR, SEEK_END
        REQUIRE(lseek(fd, 5, SEEK_SET) == 5);
        REQUIRE(lseek(fd, 3, SEEK_CUR) == 8);
        REQUIRE(lseek(fd, -2, SEEK_CUR) == 6);
        REQUIRE(lseek(fd, 0, SEEK_END) == 16);
        REQUIRE(lseek(fd, -4, SEEK_END) == 12);

        // Negative / invalid seeks must return (off_t)-1 (not 0xffffffff) with EINVAL
        errno = 0;
        REQUIRE(lseek(fd, -1, SEEK_SET) == static_cast<off_t>(-1));
        REQUIRE(errno == EINVAL);

        errno = 0;
        REQUIRE(lseek(fd, -100, SEEK_END) == static_cast<off_t>(-1));
        REQUIRE(errno == EINVAL);

        errno = 0;
        REQUIRE(lseek(fd, 0, 99) == static_cast<off_t>(-1));
        REQUIRE(errno == EINVAL);

        // Signed off_t overflow in SEEK_CUR / SEEK_END must fail with EOVERFLOW
        off_t const max_off = std::numeric_limits<off_t>::max();
        REQUIRE(lseek(fd, 1, SEEK_SET) == 1);

        errno = 0;
        REQUIRE(lseek(fd, max_off, SEEK_CUR) == static_cast<off_t>(-1));
        REQUIRE(errno == EOVERFLOW);

        errno = 0;
        REQUIRE(lseek(fd, max_off, SEEK_END) == static_cast<off_t>(-1));
        REQUIRE(errno == EOVERFLOW);

        // 4 GB offset on 64-bit off_t must fail with EOVERFLOW (not truncate to 0)
        if constexpr (sizeof(off_t) > 4)
        {
            off_t const four_gb = static_cast<off_t>(0x100000000LL);
            errno = 0;
            REQUIRE(lseek(fd, four_gb, SEEK_SET) == static_cast<off_t>(-1));
            REQUIRE(errno == EOVERFLOW);
        }

        REQUIRE(close(fd) == 0);

        // fseeko / ftello round-trip
        FILE * const fp = fopen(test_file.c_str(), "rb");
        REQUIRE(fp != nullptr);
        REQUIRE(fseeko(fp, 10, SEEK_SET) == 0);
        REQUIRE(ftello(fp) == 10);
        REQUIRE(fgetc(fp) == 'A');
        REQUIRE(fseeko(fp, -2, SEEK_END) == 0);
        REQUIRE(ftello(fp) == 14);
        REQUIRE(fgetc(fp) == 'E');
        REQUIRE(fclose(fp) == 0);

        fs::remove(test_file);
        REQUIRE_FALSE(fs::exists(test_file));
    }
    catch (std::exception const &e)
    {
        FAIL("Exception in lseek and fseeko offset handling: " << e.what());
    }
}

TEST_CASE("File times in stat, fstat, utimes and utimensat")
{
    fs::path const test_file = "filetime_test.txt";
    fs::path const test_dir = "filetime_test_dir";

    CTimer * const timer = CTimer::Get();
    int const saved_tz = timer->GetTimeZone();
    unsigned const saved_time = timer->GetTime();

    try
    {
        if (fs::exists(test_file))
        {
            fs::remove(test_file);
        }
        if (fs::exists(test_dir))
        {
            remove_all_manual(test_dir);
        }

        // Use a non-zero timezone (UTC+1) and a known UTC wall time
        REQUIRE(timer->SetTimeZone(60));
        unsigned const base_utc = 1750000000U; // 2025-06-15 15:06:40 UTC
        REQUIRE(timer->SetTime(base_utc, FALSE));

        // Create file and verify stat() and fstat() report the current timestamp
        {
            std::ofstream ofs(test_file.string(), std::ios::binary);
            ofs << "timestamps";
            ofs.close();
        }

        struct stat st {};
        REQUIRE(stat(test_file.c_str(), &st) == 0);
        REQUIRE(st.st_mtime >= static_cast<time_t>(base_utc - 2));
        REQUIRE(st.st_mtime <= static_cast<time_t>(base_utc + 10));
        REQUIRE(st.st_atime == st.st_mtime);
        REQUIRE(st.st_ctime == st.st_mtime);
        REQUIRE(st.st_mtim.tv_nsec == 0);

        int const fd = open(test_file.c_str(), O_RDONLY);
        REQUIRE(fd >= 0);
        struct stat fst {};
        REQUIRE(fstat(fd, &fst) == 0);
        REQUIRE(fst.st_mtime == st.st_mtime);
        REQUIRE(fst.st_atime == st.st_atime);
        REQUIRE(fst.st_ctime == st.st_ctime);
        REQUIRE(close(fd) == 0);

        // utimes() on a file (odd second must round down to 2-second FAT resolution)
        time_t const target_odd = static_cast<time_t>(1700000001L);
        struct timeval tv[2] = { { 1600000000L, 0 }, { target_odd, 0 } };
        REQUIRE(utimes(test_file.c_str(), tv) == 0);
        REQUIRE(stat(test_file.c_str(), &st) == 0);
        REQUIRE(st.st_mtime == target_odd - 1);

        // utimes() with nullptr sets current time
        REQUIRE(utimes(test_file.c_str(), nullptr) == 0);
        REQUIRE(stat(test_file.c_str(), &st) == 0);
        REQUIRE(st.st_mtime >= static_cast<time_t>(base_utc - 2));
        REQUIRE(st.st_mtime <= static_cast<time_t>(base_utc + 10));

        // utimes() on a directory
        REQUIRE(fs::create_directory(test_dir));
        time_t const dir_time = static_cast<time_t>(1704067200L); // 2024-01-01 00:00:00 UTC
        struct timeval dir_tv[2] = { { dir_time, 0 }, { dir_time, 0 } };
        REQUIRE(utimes(test_dir.c_str(), dir_tv) == 0);
        REQUIRE(stat(test_dir.c_str(), &st) == 0);
        REQUIRE(st.st_mtime == dir_time);

        // utimes() invalid tv_usec validation for both times[0] and times[1]
        struct timeval bad_tv[2] = { { dir_time, -1 }, { dir_time, 0 } };
        errno = 0;
        REQUIRE(utimes(test_file.c_str(), bad_tv) == -1);
        REQUIRE(errno == EINVAL);

        bad_tv[0].tv_usec = 1000000;
        errno = 0;
        REQUIRE(utimes(test_file.c_str(), bad_tv) == -1);
        REQUIRE(errno == EINVAL);

        bad_tv[0].tv_usec = 0;
        bad_tv[1].tv_usec = -1;
        errno = 0;
        REQUIRE(utimes(test_file.c_str(), bad_tv) == -1);
        REQUIRE(errno == EINVAL);

        // utimes() out-of-range dates
        struct timeval pre1980_tv[2] = { { 0, 0 }, { 1000, 0 } };
        errno = 0;
        REQUIRE(utimes(test_file.c_str(), pre1980_tv) == -1);
        REQUIRE(errno == EINVAL);

        if constexpr (sizeof(time_t) > 4)
        {
            // Year 2108, LLONG_MAX, and year 2^32 + 2000 wraparound trap
            time_t const out_of_range[] = {
                static_cast<time_t>(4354819200LL),
                std::numeric_limits<time_t>::max(),
                std::numeric_limits<time_t>::min(),
                static_cast<time_t>(135536077762012800LL)
            };
            for (time_t const bad_t : out_of_range)
            {
                struct timeval oor_tv[2] = { { 0, 0 }, { bad_t, 0 } };
                errno = 0;
                REQUIRE(utimes(test_file.c_str(), oor_tv) == -1);
                REQUIRE(errno == EINVAL);
            }
        }

        // utimensat() explicit time and AT_SYMLINK_NOFOLLOW
        time_t const ts_target = static_cast<time_t>(1710000000L);
        struct timespec ts[2] = { { 0, UTIME_OMIT }, { ts_target, 0 } };
        REQUIRE(utimensat(AT_FDCWD, test_file.c_str(), ts, 0) == 0);
        REQUIRE(stat(test_file.c_str(), &st) == 0);
        REQUIRE(st.st_mtime == ts_target);

        time_t const ts_target2 = static_cast<time_t>(1720000000L);
        ts[1].tv_sec = ts_target2;
        REQUIRE(utimensat(AT_FDCWD, test_file.c_str(), ts, AT_SYMLINK_NOFOLLOW) == 0);
        REQUIRE(stat(test_file.c_str(), &st) == 0);
        REQUIRE(st.st_mtime == ts_target2);

        // utimensat() with UTIME_OMIT leaves mtime unchanged and checks existence
        struct timespec omit_ts[2] = { { 0, UTIME_OMIT }, { 0, UTIME_OMIT } };
        REQUIRE(utimensat(AT_FDCWD, test_file.c_str(), omit_ts, 0) == 0);
        REQUIRE(stat(test_file.c_str(), &st) == 0);
        REQUIRE(st.st_mtime == ts_target2);

        errno = 0;
        REQUIRE(utimensat(AT_FDCWD, "no_such_file_for_utimensat.txt", omit_ts, 0) == -1);
        REQUIRE(errno == ENOENT);

        // utimensat() with UTIME_NOW and nullptr
        struct timespec now_ts[2] = { { 0, UTIME_OMIT }, { 0, UTIME_NOW } };
        REQUIRE(utimensat(AT_FDCWD, test_file.c_str(), now_ts, 0) == 0);
        REQUIRE(stat(test_file.c_str(), &st) == 0);
        REQUIRE(st.st_mtime >= static_cast<time_t>(base_utc - 2));

        // utimensat() error cases: invalid flags, non-AT_FDCWD, invalid times[0] / times[1]
        errno = 0;
        REQUIRE(utimensat(AT_FDCWD, test_file.c_str(), ts, AT_SYMLINK_NOFOLLOW << 1) == -1);
        REQUIRE(errno == EINVAL);

        errno = 0;
        REQUIRE(utimensat(3, test_file.c_str(), ts, 0) == -1);
        REQUIRE(errno == ENOTSUP);

        struct timespec bad_ts[2] = { { 0, -5 }, { 0, UTIME_OMIT } };
        errno = 0;
        REQUIRE(utimensat(AT_FDCWD, test_file.c_str(), bad_ts, 0) == -1);
        REQUIRE(errno == EINVAL);

        bad_ts[0].tv_nsec = 0;
        bad_ts[1].tv_nsec = 1000000000L;
        errno = 0;
        REQUIRE(utimensat(AT_FDCWD, test_file.c_str(), bad_ts, 0) == -1);
        REQUIRE(errno == EINVAL);

        // std::filesystem::last_write_time() round-trip
        auto const initial_ft = fs::last_write_time(test_file);
        auto const shifted_ft = initial_ft - std::chrono::seconds(120);
        fs::last_write_time(test_file, shifted_ft);
        REQUIRE(fs::last_write_time(test_file) == shifted_ft);

        // Cleanup
        fs::remove(test_file);
        remove_all_manual(test_dir);
        REQUIRE_FALSE(fs::exists(test_file));
        REQUIRE_FALSE(fs::exists(test_dir));
    }
    catch (std::exception const &e)
    {
        timer->SetTimeZone(saved_tz);
        timer->SetTime(saved_time, TRUE);
        FAIL("Exception in File times test: " << e.what());
    }

    timer->SetTimeZone(saved_tz);
    timer->SetTime(saved_time, TRUE);
}

TEST_CASE("ENOENT for missing directories and invalid drives")
{
    char const * const paths[] = {
        "/no_such_dir/file.txt",
        "no_such_dir/file.txt",
        "9:/file.txt",
        "BOGUS:/file.txt"
    };

    time_t const valid_time = static_cast<time_t>(1704067200L);
    struct timeval const tv[2] = { { valid_time, 0 }, { valid_time, 0 } };
    struct timespec const ts[2] = { { 0, UTIME_OMIT }, { valid_time, 0 } };
    struct timespec const omit_ts[2] = { { 0, UTIME_OMIT }, { 0, UTIME_OMIT } };

    for (char const * const path : paths)
    {
        CAPTURE(path);

        errno = 0;
        REQUIRE(open(path, O_RDONLY) == -1);
        REQUIRE(errno == ENOENT);

        errno = 0;
        REQUIRE(open(path, O_CREAT | O_WRONLY, 0666) == -1);
        REQUIRE(errno == ENOENT);

        struct stat st {};
        errno = 0;
        REQUIRE(stat(path, &st) == -1);
        REQUIRE(errno == ENOENT);

        errno = 0;
        REQUIRE(lstat(path, &st) == -1);
        REQUIRE(errno == ENOENT);

        errno = 0;
        REQUIRE(truncate(path, 0) == -1);
        REQUIRE(errno == ENOENT);

        errno = 0;
        REQUIRE(unlink(path) == -1);
        REQUIRE(errno == ENOENT);

        errno = 0;
        REQUIRE(rmdir(path) == -1);
        REQUIRE(errno == ENOENT);

        errno = 0;
        REQUIRE(utimes(path, tv) == -1);
        REQUIRE(errno == ENOENT);

        errno = 0;
        REQUIRE(utimensat(AT_FDCWD, path, ts, 0) == -1);
        REQUIRE(errno == ENOENT);

        errno = 0;
        REQUIRE(utimensat(AT_FDCWD, path, omit_ts, 0) == -1);
        REQUIRE(errno == ENOENT);

        errno = 0;
        REQUIRE(mknod(path, S_IFREG | 0666, 0) == -1);
        REQUIRE(errno == ENOENT);

        errno = 0;
        REQUIRE(mkdir(path, 0777) == -1);
        REQUIRE(errno == ENOENT);

        errno = 0;
        REQUIRE(rename(path, "renamed_target.txt") == -1);
        REQUIRE(errno == ENOENT);

        errno = 0;
        REQUIRE(chdir(path) == -1);
        REQUIRE(errno == ENOENT);

        errno = 0;
        REQUIRE(opendir(path) == nullptr);
        REQUIRE(errno == ENOENT);
    }

    // Verify mknod() succeeds for a new file and returns EEXIST if it exists
    char const * const mknod_file = "mknod_test_file.txt";
    if (fs::exists(mknod_file))
    {
        fs::remove(mknod_file);
    }

    REQUIRE(mknod(mknod_file, S_IFREG | 0666, 0) == 0);
    REQUIRE(fs::exists(mknod_file));

    errno = 0;
    REQUIRE(mknod(mknod_file, S_IFREG | 0666, 0) == -1);
    REQUIRE(errno == EEXIST);

    fs::remove(mknod_file);
    REQUIRE_FALSE(fs::exists(mknod_file));
}

TEST_CASE("stat st_blksize, st_blocks, and stdio 4 KB buffering")
{
    fs::path const test_file = "blksize_test.bin";
    constexpr size_t file_size = 10000; // spans multiple 4 KB buffers; not a multiple of 512

    if (fs::exists(test_file))
    {
        fs::remove(test_file);
    }

    // Write a deterministic pattern across multiple 4 KB blocks via stdio
    std::vector<unsigned char> expected(file_size);
    for (size_t i = 0; i < file_size; ++i)
    {
        expected[i] = static_cast<unsigned char>((i * 37U + 13U) & 0xffU);
    }

    FILE * const wfp = fopen(test_file.c_str(), "wb");
    REQUIRE(wfp != nullptr);
    REQUIRE(fwrite(expected.data(), 1, file_size, wfp) == file_size);
    REQUIRE(fclose(wfp) == 0);

    // Verify stat() reports 4096-byte preferred I/O block size and 512-byte st_blocks units
    struct stat st {};
    REQUIRE(stat(test_file.c_str(), &st) == 0);
    REQUIRE(st.st_size == static_cast<off_t>(file_size));
    REQUIRE(st.st_blksize == 4096);
    REQUIRE(st.st_blocks == static_cast<blkcnt_t>((file_size + 511) / 512));

    // Verify fstat() agrees with stat()
    int const fd = open(test_file.c_str(), O_RDONLY);
    REQUIRE(fd >= 0);
    struct stat fst {};
    REQUIRE(fstat(fd, &fst) == 0);
    REQUIRE(fst.st_blksize == 4096);
    REQUIRE(fst.st_blocks == st.st_blocks);
    REQUIRE(close(fd) == 0);

    // Verify stdio read and fseeko across 4 KB block boundaries
    FILE * const rfp = fopen(test_file.c_str(), "rb");
    REQUIRE(rfp != nullptr);

    std::vector<unsigned char> actual(file_size);
    REQUIRE(fread(actual.data(), 1, file_size, rfp) == file_size);
    REQUIRE(actual == expected);

    // Seek across 4 KB boundaries and verify bytes
    size_t const probe_offsets[] = { 0, 511, 512, 4095, 4096, 4097, 8191, 8192, file_size - 1 };
    for (size_t const off : probe_offsets)
    {
        CAPTURE(off);
        REQUIRE(fseeko(rfp, static_cast<off_t>(off), SEEK_SET) == 0);
        REQUIRE(ftello(rfp) == static_cast<off_t>(off));
        int const ch = fgetc(rfp);
        REQUIRE(ch == static_cast<int>(expected[off]));
    }
    REQUIRE(fclose(rfp) == 0);

    // Verify console descriptor reports st_blksize == 0 (falls back to BUFSIZ)
    struct stat console_st {};
    REQUIRE(fstat(STDIN_FILENO, &console_st) == 0);
    REQUIRE(console_st.st_blksize == 0);

    fs::remove(test_file);
    REQUIRE_FALSE(fs::exists(test_file));
}
