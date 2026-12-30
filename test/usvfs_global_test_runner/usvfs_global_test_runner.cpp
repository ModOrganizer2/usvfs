#include <gtest/gtest.h>

#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <string>

#include <gtest_utils.h>
#include <test_helpers.h>
#include <usvfs.h>

#include "usvfs_global_test_fixture.h"

// path and exact content of everything in a folder (the content is empty for folders),
// unlike ASSERT_DIRECTORY_EQ this does not ignore spaces and line endings
//
std::map<std::string, std::string> snapshot(const std::filesystem::path& folder)
{
  std::map<std::string, std::string> result;
  for (const auto& it : std::filesystem::recursive_directory_iterator{folder}) {
    std::string& content = result[it.path().string()];
    if (!it.is_directory()) {
      const auto bytes = test::read_small_file(it.path());
      content.assign(bytes.begin(), bytes.end());
    }
  }
  return result;
}

TEST_F(UsvfsGlobalTest, BasicTest)
{
  ASSERT_EQ(0, Run());
  ASSERT_DIRECTORY_EQ(ExpectedFolder(), ActualFolder());
}

TEST_F(UsvfsGlobalTest, BoostFilesystemTest)
{
  ASSERT_EQ(0, Run());
  ASSERT_DIRECTORY_EQ(ExpectedFolder(), ActualFolder());
}

TEST_F(UsvfsGlobalTest, RedFileSystemTest)
{
  SetUpOverwrite(true);
  ASSERT_EQ(0, Run());
  ASSERT_DIRECTORY_EQ(ExpectedFolder(), ActualFolder());
}

TEST_F(UsvfsGlobalTest, SkipFilesTest)
{
  SetUpOverwrite(true);

  usvfsAddSkipFileSuffix(L".skip");

  ASSERT_EQ(0, Run());
  ASSERT_DIRECTORY_EQ(ExpectedFolder(), ActualFolder());
}

// a folder linked without LINKFLAG_REPLACE is merged with the actual one
//
TEST_F(UsvfsGlobalTest, OverlayFolderTest)
{
  ASSERT_EQ(0, Run());
  ASSERT_DIRECTORY_EQ(ExpectedFolder(), ActualFolder());
}

TEST_F(UsvfsGlobalTest, ReplaceFolderTest)
{
  const auto data = ActualFolder() / "data";
  const auto mods = ActualFolder() / "mods";

  const auto data_before = snapshot(data);
  const auto mods_before = snapshot(mods);
  ASSERT_FALSE(data_before.empty());
  ASSERT_FALSE(mods_before.empty());

  // check the files even if this fails
  EXPECT_EQ(0, Run());

  // the actual files must not have been touched in any way, whatever was done to them
  // in the hooked process should have ended up in the replace folder
  EXPECT_EQ(data_before, snapshot(data));
  EXPECT_EQ(mods_before, snapshot(mods));
  ASSERT_DIRECTORY_EQ(ExpectedFolder(), ActualFolder());
}

// a replaced folder stays replaced regardless of when other links are added
//
TEST_F(UsvfsGlobalTest, ReplaceFolderOrderTest)
{
  const auto data  = ActualFolder() / "data";
  const auto other = ActualFolder() / "other";

  const auto check = [&](const char* name, const std::function<void()>& addLinks) {
    SCOPED_TRACE(name);

    // start with clean folders each time
    SetUp();
    const auto data_before = snapshot(data);
    ASSERT_FALSE(data_before.empty());

    // check the files even if this fails
    EXPECT_EQ(0, Run(addLinks));
    EXPECT_EQ(data_before, snapshot(data));
    ASSERT_DIRECTORY_EQ(ExpectedFolder(), ActualFolder());
  };

  // by default, the replaced folder is linked after mods and overwrite
  check("replace last", {});

  check("same destination afterwards", [&] {
    ASSERT_TRUE(usvfsVirtualLinkDirectoryStatic(
        (other / "saves").c_str(), (data / "saves").c_str(),
        LINKFLAG_CREATETARGET | LINKFLAG_RECURSIVE));
  });

  check("parent afterwards", [&] {
    ASSERT_TRUE(usvfsVirtualLinkDirectoryStatic(
        other.c_str(), data.c_str(), LINKFLAG_CREATETARGET | LINKFLAG_RECURSIVE));
  });
}

// a running process must not get access to the actual folder when the links are
// cleared, e.g. because they are about to be rebuilt for another process
//
TEST_F(UsvfsGlobalTest, ReplaceFolderClearTest)
{
  const auto data        = ActualFolder() / "data";
  const auto data_before = snapshot(data);
  ASSERT_FALSE(data_before.empty());

  const HANDLE started = CreateEventW(nullptr, TRUE, FALSE, L"usvfs_test_started");
  const HANDLE cleared = CreateEventW(nullptr, TRUE, FALSE, L"usvfs_test_cleared");
  ASSERT_TRUE(started != nullptr && cleared != nullptr);

  auto clear = std::async(std::launch::async, [&] {
    if (WaitForSingleObject(started, 30000) == WAIT_OBJECT_0) {
      usvfsClearVirtualMappings();
      SetEvent(cleared);
    }
  });

  EXPECT_EQ(0, Run());
  clear.wait();
  CloseHandle(started);
  CloseHandle(cleared);

  EXPECT_EQ(data_before, snapshot(data));
  ASSERT_DIRECTORY_EQ(ExpectedFolder(), ActualFolder());
}

TEST_F(UsvfsGlobalTest, ReplaceFolderTwiceTest)
{
  // the parent of the destination has to exist
  create_directories(ActualFolder());

  const auto folder = ActualFolder() / "folder";
  const auto first  = ActualFolder() / "first";
  const auto second = ActualFolder() / "second";

  ASSERT_TRUE(
      usvfsVirtualLinkDirectoryStatic(first.c_str(), folder.c_str(), LINKFLAG_REPLACE));

  // the first link is kept
  for (const auto& destination : {folder, folder / "inside"}) {
    ASSERT_FALSE(usvfsVirtualLinkDirectoryStatic(second.c_str(), destination.c_str(),
                                                 LINKFLAG_REPLACE));
    ASSERT_EQ(ERROR_ALREADY_EXISTS, GetLastError());
  }

  // it can't be overwritten by a file either
  ASSERT_FALSE(usvfsVirtualLinkFile(second.c_str(), folder.c_str(), 0));
  ASSERT_EQ(ERROR_FILE_EXISTS, GetLastError());

  usvfsClearVirtualMappings();
  ASSERT_TRUE(usvfsVirtualLinkDirectoryStatic(second.c_str(), folder.c_str(),
                                              LINKFLAG_REPLACE));
}

TEST_F(UsvfsGlobalTest, ReplaceFolderOverlapTest)
{
  // the parent of the destination has to exist
  create_directories(ActualFolder());

  const auto folder = ActualFolder() / "folder";
  const auto inside = folder / "inside";
  const auto beside = ActualFolder() / "folder2";

  for (const auto& [source, destination] :
       {std::pair{folder, folder}, std::pair{folder, inside}, std::pair{inside, folder},
        std::pair{inside, folder / "other" / ".." / "INSIDE"}}) {
    ASSERT_FALSE(usvfsVirtualLinkDirectoryStatic(source.c_str(), destination.c_str(),
                                                 LINKFLAG_REPLACE));
    ASSERT_EQ(ERROR_INVALID_PARAMETER, GetLastError());
  }

  // only has the same prefix
  ASSERT_TRUE(usvfsVirtualLinkDirectoryStatic(beside.c_str(), folder.c_str(),
                                              LINKFLAG_REPLACE));
}

int main(int argc, char* argv[])
{
  // load the USVFS DLL
  //
  const auto usvfs_dll =
      test::path_of_usvfs_lib(test::platform_dependant_executable("usvfs", "dll"));
  test::ScopedLoadLibrary loadDll(usvfs_dll.c_str());
  if (!loadDll) {
    std::wcerr << L"ERROR: failed to load usvfs dll: " << usvfs_dll.c_str() << L", "
               << GetLastError() << L"\n";
    return 3;
  }

  testing::InitGoogleTest(&argc, argv);

  UsvfsGlobalTest::ForceUsvfsLogs();

  usvfsInitLogging(false);

  return RUN_ALL_TESTS();
}
