#include <gtest/gtest.h>

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <filesystem>
#include <fstream>

#include <boost/filesystem.hpp>

#include <gmock/gmock-matchers.h>
#include <gtest_utils.h>

// anonymous class that allow tests to access parameters (currently only where the
// virtualized data folder is)
//
class
{
  bool initialize(int argc, char* argv[])
  {
    // extract the data path
    if (argc != 2) {
      std::cerr << "missing data path, aborting\n";
      return false;
    }
    m_data = std::filesystem::path{argv[1]};

    if (!exists(m_data)) {
      std::cerr << "data path '" << m_data.string() << "'does not exist\n";
      return false;
    }

    return true;
  }

  friend int main(int argc, char* argv[]);
  std::filesystem::path m_data;

public:
  const auto& data() const { return m_data; }
} parameters;

// simple guard for handle
class HandleGuard
{
  HANDLE m_handle = INVALID_HANDLE_VALUE;

public:
  HandleGuard() = default;
  HandleGuard(HANDLE handle) : m_handle{handle} {}

  ~HandleGuard() { close(); }

  operator HANDLE() { return m_handle; }

  void close()
  {
    if (m_handle != INVALID_HANDLE_VALUE) {
      ::CloseHandle(m_handle);
      m_handle = INVALID_HANDLE_VALUE;
    }
  }
};

// simple function to write content to a specified path
void write_content(const std::filesystem::path& path, const std::string_view content)
{
  std::ofstream ofs{path};
  ofs << content;
}

// names of the files and folders directly in the given folder
std::vector<std::string> list_names(const std::filesystem::path& folder)
{
  std::vector<std::string> names;
  for (const auto& it : std::filesystem::directory_iterator{folder}) {
    names.push_back(it.path().filename().string());
  }
  return names;
}

// try to open a file, returns the error code
DWORD open_error(const std::filesystem::path& path, DWORD disposition)
{
  HandleGuard hdl = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, disposition,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
  return hdl == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
}

// try to get the attributes of a file, returns the error code
DWORD attributes_error(const std::filesystem::path& path)
{
  const DWORD attributes = GetFileAttributesW(path.c_str());
  return attributes == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_SUCCESS;
}

// rename a file using a handle instead of MoveFileEx(), replaces existing files
bool rename_by_handle(const std::filesystem::path& from,
                      const std::filesystem::path& to)
{
  HandleGuard hdl = CreateFileW(from.c_str(), DELETE, FILE_SHARE_READ, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

  const DWORD name_size = static_cast<DWORD>(to.native().size() * sizeof(WCHAR));
  std::vector<char> buffer(sizeof(FILE_RENAME_INFO) + name_size);

  auto* info = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());

  info->ReplaceIfExists = TRUE;
  info->FileNameLength  = name_size;
  memcpy(info->FileName, to.c_str(), name_size);

  return SetFileInformationByHandle(hdl, FileRenameInfo, info,
                                    static_cast<DWORD>(buffer.size()));
}

TEST(BasicTest, SimpleTest)
{
  const auto data = parameters.data();

  ASSERT_TRUE(exists(data));
  ASSERT_TRUE(exists(data / "docs"));
  ASSERT_TRUE(exists(data / "empty"));
  ASSERT_TRUE(exists(data / "docs" / "doc.txt"));
  ASSERT_TRUE(exists(data / "readme.txt"));

  // should remove mods/mod1/info.txt
  ASSERT_TRUE(exists(data / "info.txt"));
  remove(data / "info.txt");
  ASSERT_FALSE(exists(data / "info.txt"));

  {
    // retrieve the path of data using GetFinalPathNameByHandleW() to
    // compare later on
    std::filesystem::path dataPathFromHandle;
    {
      HandleGuard hdl = CreateFileW(data.c_str(), GENERIC_READ, 0, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
      ASSERT_NE(INVALID_HANDLE_VALUE, (HANDLE)hdl);

      WCHAR filepath[1024];
      const auto length = GetFinalPathNameByHandleW(
          hdl, filepath, sizeof(filepath) / sizeof(WCHAR), FILE_NAME_NORMALIZED);
      ASSERT_NE(0, length);

      dataPathFromHandle = std::filesystem::path(std::wstring(filepath, length));
    }

    const auto doc_txt = data / "docs" / "doc.txt";
    HandleGuard hdl = CreateFileW(doc_txt.c_str(), GENERIC_READ, 0, nullptr,
                                  OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    ASSERT_NE(INVALID_HANDLE_VALUE, (HANDLE)hdl);

    WCHAR filepath[1024];
    const auto length = GetFinalPathNameByHandleW(
        hdl, filepath, sizeof(filepath) / sizeof(WCHAR), FILE_NAME_NORMALIZED);
    ASSERT_NE(0, length);

    ASSERT_EQ(dataPathFromHandle / "docs" / "doc.txt",
              std::filesystem::path(std::wstring(filepath, length)));
  }

  {
    // retrieve the path of data using GetFileInformationByHandleEx() to
    // compare later on
    std::filesystem::path dataPathFromHandle;
    {
      HandleGuard hdl = CreateFileW(data.c_str(), GENERIC_READ, 0, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
      ASSERT_NE(INVALID_HANDLE_VALUE, (HANDLE)hdl);

      char buffer[4096];
      ASSERT_TRUE(
          GetFileInformationByHandleEx(hdl, FileNameInfo, buffer, sizeof(buffer)));
      auto* info = reinterpret_cast<FILE_NAME_INFO*>(buffer);

      dataPathFromHandle = std::filesystem::path(
          std::wstring_view(info->FileName, info->FileNameLength / 2));
    }

    const auto info_txt = data / "readme.txt";
    HandleGuard hdl = CreateFileW(info_txt.c_str(), GENERIC_READ, 0, nullptr,
                                  OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    ASSERT_NE(INVALID_HANDLE_VALUE, (HANDLE)hdl);

    char buffer[4096];
    ASSERT_TRUE(
        GetFileInformationByHandleEx(hdl, FileNameInfo, buffer, sizeof(buffer)));

    auto* info = reinterpret_cast<FILE_NAME_INFO*>(buffer);

    ASSERT_EQ(dataPathFromHandle / "readme.txt",
              std::filesystem::path(
                  std::wstring_view(info->FileName, info->FileNameLength / 2)));
  }
}

TEST(BoostFilesystemTest, BoostFilesystemTest)
{
  using namespace boost::filesystem;

  const path data{parameters.data().native()};

  std::vector<std::string> contents;
  for (recursive_directory_iterator it{data}; it != recursive_directory_iterator{};
       ++it) {
    contents.push_back(relative(it->path(), data).string());
  }
  ASSERT_THAT(contents, ::testing::UnorderedElementsAre(
                            ".gitkeep", "docs", "docs\\doc.txt", "docs\\subdocs",
                            "docs\\subdocs\\.gitkeep"));
}

// see https://github.com/ModOrganizer2/modorganizer/issues/2039 for context
//
TEST(RedFileSystemTest, RedFileSystemTest)
{
  const auto data = parameters.data();

  const auto storages_path   = data / "r6" / "storages";
  const auto hudpainter_path = storages_path / "HUDPainter";

  ASSERT_TRUE(exists(hudpainter_path / "DEFAULT.json"));

  // TEST.json does not exist, so will be created in overwrite - this mainly check that
  // weakly_canonical returns the path under data/ and not the actual path under
  // overwrite/
  //
  // this relies on the hook for NtQueryInformationFile
  //
  ASSERT_FALSE(exists(hudpainter_path / "TEST.json"));
  ASSERT_EQ(hudpainter_path / "TEST.json",
            weakly_canonical(hudpainter_path / "TEST.json"));
  write_content(hudpainter_path / "TEST.json", "{}");
}

TEST(SkipFilesTest, SkipFilesTest)
{
  const auto data = parameters.data();

  // file in mod1 should have been skipped
  ASSERT_FALSE(exists(data / "readme.skip"));

  // docs/doc.skip should come from data, not mods1/docs/doc.skip
  ASSERT_CONTENT_EQ("doc.skip in data/docs", data / "docs" / "doc.skip");

  // write to readme.skip should create a file in overwrite
  write_content(data / "readme.skip", "readme.skip in overwrite");
}

TEST(OverlayFolderTest, OverlayFolderTest)
{
  const auto saves = parameters.data() / "saves";

  ASSERT_THAT(list_names(saves),
              ::testing::UnorderedElementsAre("mod.sav", "real.sav", "shared.sav"));
  ASSERT_CONTENT_EQ("mod mod.sav", saves / "mod.sav");
  ASSERT_CONTENT_EQ("real real.sav", saves / "real.sav");
  ASSERT_CONTENT_EQ("mod shared.sav", saves / "shared.sav");
}

// in the following tests, data/saves is replaced by a different folder. Most of the
// files that are used also exist in the actual data/saves, the test runner checks that
// these are left alone
//
// the tests share the same folder and rely on running in this order

TEST(ReplaceFolderTest, List)
{
  const auto saves = parameters.data() / "saves";

  ASSERT_THAT(list_names(saves),
              ::testing::UnorderedElementsAre("AutoSave", "delete.sav", "handle.sav",
                                              "profile.sav", "rename.sav",
                                              "replaced.sav", "shared.sav"));
  ASSERT_THAT(list_names(saves / "AutoSave"),
              ::testing::UnorderedElementsAre("metadata.json", "sav.dat"));

  // boost opens sub-folders relative to the handle of their parent
  const boost::filesystem::path boost_saves{saves.native()};
  std::vector<std::string> contents;
  for (boost::filesystem::recursive_directory_iterator it{boost_saves};
       it != boost::filesystem::recursive_directory_iterator{}; ++it) {
    contents.push_back(it->path().filename().string());
  }
  ASSERT_THAT(contents, ::testing::UnorderedElementsAre(
                            "AutoSave", "delete.sav", "handle.sav", "metadata.json",
                            "profile.sav", "rename.sav", "replaced.sav", "sav.dat",
                            "shared.sav"));

  // searching for a name that only exists in the actual folder
  WIN32_FIND_DATAW find_data;
  ASSERT_EQ(INVALID_HANDLE_VALUE,
            FindFirstFileW((saves / "real.sav").c_str(), &find_data));
}

TEST(ReplaceFolderTest, NotFound)
{
  const auto saves = parameters.data() / "saves";

  // only in the actual folder
  ASSERT_EQ(ERROR_FILE_NOT_FOUND, attributes_error(saves / "real.sav"));
  ASSERT_EQ(ERROR_PATH_NOT_FOUND, attributes_error(saves / "RealOnly" / "sav.dat"));
  ASSERT_EQ(ERROR_FILE_NOT_FOUND, open_error(saves / "real.sav", OPEN_EXISTING));
  ASSERT_EQ(ERROR_FILE_NOT_FOUND, open_error(saves / "real.sav", TRUNCATE_EXISTING));

  // only in the mod that is linked to the same folder
  ASSERT_FALSE(exists(saves / "mod.sav"));
}

TEST(ReplaceFolderTest, PathForms)
{
  const auto saves  = parameters.data() / "saves";
  const auto shared = saves / "shared.sav";
  const auto longer = L"\\\\?\\" + shared.native();

  ASSERT_CONTENT_EQ("profile shared.sav", shared);
  ASSERT_CONTENT_EQ("profile shared.sav", longer);
  ASSERT_CONTENT_EQ("profile shared.sav", shared.generic_wstring());
  ASSERT_CONTENT_EQ("profile shared.sav",
                    parameters.data() / "docs" / ".." / "saves" / "shared.sav");
  ASSERT_CONTENT_EQ("profile shared.sav", saves / "AutoSave" / ".." / "shared.sav");

  std::wstring upper = shared.native();
  CharUpperW(upper.data());
  ASSERT_CONTENT_EQ("profile shared.sav", upper);

  // leaving the replaced folder
  ASSERT_CONTENT_EQ("real real.txt", saves / ".." / "docs" / "real.txt");

  // relative to the current directory
  const auto previous = std::filesystem::current_path();
  current_path(saves);
  const bool real_exists = std::filesystem::exists("real.sav");
  const auto content     = AssertContentEquals("profile shared.sav", "shared.sav");
  current_path(previous);
  ASSERT_FALSE(real_exists);
  ASSERT_TRUE(content);
}

TEST(ReplaceFolderTest, Write)
{
  const auto saves = parameters.data() / "saves";

  // overwrite
  write_content(saves / "shared.sav", "overwritten");
  ASSERT_CONTENT_EQ("overwritten", saves / "shared.sav");

  // create
  write_content(saves / "real.sav", "created");
  ASSERT_CONTENT_EQ("created", saves / "real.sav");

  // must fail and not create anything in the actual folder, where it does not exist
  ASSERT_EQ(ERROR_FILE_EXISTS, open_error(saves / "profile.sav", CREATE_NEW));

  // this folder only exists in the actual folder until it is created
  write_content(saves / "RealOnly" / "sav.dat", "created");
  ASSERT_FALSE(exists(saves / "RealOnly" / "sav.dat"));
  ASSERT_TRUE(create_directory(saves / "RealOnly"));
  write_content(saves / "RealOnly" / "sav.dat", "created");
  ASSERT_CONTENT_EQ("created", saves / "RealOnly" / "sav.dat");
}

TEST(ReplaceFolderTest, Rename)
{
  const auto saves = parameters.data() / "saves";

  write_content(saves / "rename.tmp", "renamed");
  rename(saves / "rename.tmp", saves / "rename.sav");
  ASSERT_FALSE(exists(saves / "rename.tmp"));
  ASSERT_CONTENT_EQ("renamed", saves / "rename.sav");

  write_content(saves / "handle.tmp", "renamed by handle");
  ASSERT_TRUE(rename_by_handle(saves / "handle.tmp", saves / "handle.sav"));
  ASSERT_FALSE(exists(saves / "handle.tmp"));
  ASSERT_CONTENT_EQ("renamed by handle", saves / "handle.sav");

  // a folder that also exists in the actual folder, which must not show up afterwards
  rename(saves / "AutoSave", saves / "ManualSave");
  ASSERT_FALSE(exists(saves / "AutoSave"));
  ASSERT_CONTENT_EQ("profile sav.dat", saves / "ManualSave" / "sav.dat");
}

TEST(ReplaceFolderTest, ReplaceFileApi)
{
  const auto saves    = parameters.data() / "saves";
  const auto replaced = saves / "replaced.sav";
  const auto temp     = saves / "replaced.tmp";
  const auto backup   = saves / "replaced.bak";

  write_content(temp, "first replacement");
  ASSERT_TRUE(ReplaceFileW(replaced.c_str(), temp.c_str(), backup.c_str(), 0, nullptr,
                           nullptr));
  ASSERT_FALSE(exists(temp));
  ASSERT_CONTENT_EQ("first replacement", replaced);
  ASSERT_CONTENT_EQ("profile replaced.sav", backup);

  write_content(temp, "second replacement");
  ASSERT_TRUE(
      ReplaceFileW(replaced.c_str(), temp.c_str(), nullptr, 0, nullptr, nullptr));
  ASSERT_FALSE(exists(temp));
  ASSERT_CONTENT_EQ("second replacement", replaced);
}

TEST(ReplaceFolderTest, Copy)
{
  const auto saves = parameters.data() / "saves";

  ASSERT_TRUE(copy_file(parameters.data() / "docs" / "real.txt", saves / "copied.sav"));
  ASSERT_CONTENT_EQ("real real.txt", saves / "copied.sav");

  ASSERT_TRUE(CreateHardLinkW((saves / "linked.sav").c_str(),
                              (saves / "profile.sav").c_str(), nullptr));
  ASSERT_CONTENT_EQ("profile profile.sav", saves / "linked.sav");
}

TEST(ReplaceFolderTest, Delete)
{
  const auto saves = parameters.data() / "saves";

  // not using std::filesystem::remove() because that one deletes by handle
  ASSERT_TRUE(DeleteFileW((saves / "delete.sav").c_str()));
  ASSERT_FALSE(exists(saves / "delete.sav"));

  // deleted files are tracked for regular links, that must not get in the way here
  write_content(saves / "delete.sav", "recreated");
  ASSERT_CONTENT_EQ("recreated", saves / "delete.sav");
  ASSERT_TRUE(remove(saves / "delete.sav"));
  ASSERT_FALSE(exists(saves / "delete.sav"));

  // only in the actual folder
  ASSERT_FALSE(DeleteFileW((saves / "keep.sav").c_str()));
  ASSERT_EQ(ERROR_FILE_NOT_FOUND, GetLastError());

  ASSERT_TRUE(create_directories(saves / "Temp" / "sub"));
  write_content(saves / "Temp" / "sub" / "sav.dat", "temporary");
  ASSERT_EQ(3u, remove_all(saves / "Temp"));
  ASSERT_FALSE(exists(saves / "Temp"));
}

// other links keep working normally while there is a replaced folder
//
TEST(ReplaceFolderTest, OtherLinks)
{
  const auto docs = parameters.data() / "docs";

  ASSERT_THAT(list_names(docs), ::testing::UnorderedElementsAre("mod.txt", "real.txt"));
  ASSERT_CONTENT_EQ("mod mod.txt", docs / "mod.txt");
  ASSERT_CONTENT_EQ("real real.txt", docs / "real.txt");
}

TEST(ReplaceFolderTest, ChildProcess)
{
  std::wstring app(1024, L'\0');
  app.resize(GetModuleFileNameW(nullptr, app.data(), static_cast<DWORD>(app.size())));

  std::wstring command = L"\"" + app +
                         L"\" --gtest_filter=ReplaceFolderChildTest.* "
                         L"--gtest_brief=1 \"" +
                         parameters.data().native() + L"\"";

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  ASSERT_TRUE(CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, 0,
                             nullptr, nullptr, &si, &pi));
  HandleGuard process = pi.hProcess, thread = pi.hThread;
  WaitForSingleObject(process, INFINITE);

  DWORD exit_code = 99;
  ASSERT_TRUE(GetExitCodeProcess(process, &exit_code));
  ASSERT_EQ(0u, exit_code);
  ASSERT_CONTENT_EQ("child", parameters.data() / "saves" / "child.sav");
}

// started by the previous test
//
TEST(ReplaceFolderChildTest, ReplaceFolderChildTest)
{
  const auto saves = parameters.data() / "saves";

  ASSERT_FALSE(exists(saves / "keep.sav"));
  ASSERT_CONTENT_EQ("profile profile.sav", saves / "profile.sav");

  write_content(saves / "child.tmp", "child");
  ASSERT_TRUE(rename_by_handle(saves / "child.tmp", saves / "child.sav"));
}

// this is run multiple times with the links being added in a different order
//
TEST(ReplaceFolderOrderTest, ReplaceFolderOrderTest)
{
  const auto saves = parameters.data() / "saves";

  ASSERT_THAT(list_names(saves), ::testing::UnorderedElementsAre(
                                     "delete.sav", "profile.sav", "shared.sav"));
  ASSERT_FALSE(exists(saves / "real.sav"));
  ASSERT_CONTENT_EQ("profile shared.sav", saves / "shared.sav");

  write_content(saves / "shared.sav", "overwritten");
  write_content(saves / "real.sav", "created");
  write_content(saves / "rename.tmp", "renamed");
  rename(saves / "rename.tmp", saves / "renamed.sav");
  ASSERT_TRUE(DeleteFileW((saves / "delete.sav").c_str()));

  ASSERT_THAT(list_names(saves),
              ::testing::UnorderedElementsAre("profile.sav", "real.sav", "renamed.sav",
                                              "shared.sav"));
}

TEST(ReplaceFolderClearTest, ReplaceFolderClearTest)
{
  const auto saves = parameters.data() / "saves";
  const auto docs  = parameters.data() / "docs";

  ASSERT_TRUE(exists(docs / "mod.txt"));

  // let the test runner clear all the links
  HandleGuard started = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"usvfs_test_started");
  HandleGuard cleared = OpenEventW(SYNCHRONIZE, FALSE, L"usvfs_test_cleared");
  ASSERT_TRUE(SetEvent(started));
  ASSERT_EQ(WAIT_OBJECT_0, WaitForSingleObject(cleared, 30000));

  // regular links are gone
  ASSERT_FALSE(exists(docs / "mod.txt"));

  // the replaced folder is not
  EXPECT_THAT(list_names(saves),
              ::testing::UnorderedElementsAre("profile.sav", "shared.sav"));
  EXPECT_FALSE(exists(saves / "real.sav"));

  write_content(saves / "shared.sav", "overwritten");
  write_content(saves / "handle.tmp", "renamed by handle");
  EXPECT_TRUE(rename_by_handle(saves / "handle.tmp", saves / "handle.sav"));
}

int main(int argc, char* argv[])
{
  testing::InitGoogleTest(&argc, argv);

  // initialize parameters from remaining arguments
  if (!parameters.initialize(argc, argv)) {
    return -1;
  }

  return RUN_ALL_TESTS();
}
