// ODRYSS - Bookmark service tests (file-backed SQLite in the temp dir).
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>

#include "bookmarks/bookmark_service.h"

#include "storage/database.h"
#include "tests/unit/test_main.h"

namespace odr {

namespace {
/// Absolute path in the platform temp directory so the tests are
/// independent of the working directory they are launched from.
std::string TempDb(const char* name) {
  return (std::filesystem::temp_directory_path() / name).string();
}

/// File-backed database so persistence across "reopens" is real.
std::unique_ptr<Database> OpenFileDb(const std::string& path) {
  std::remove(path.c_str());
  std::remove((path + "-wal").c_str());
  std::remove((path + "-shm").c_str());
  auto db = std::make_unique<Database>();
  ODR_EXPECT(db->Open(path));
  ODR_EXPECT(db->Migrate());
  return db;
}
}  // namespace

ODR_TEST(bookmarks_defaults) {
  auto db = OpenFileDb(TempDb("odryss-test-bm1.db"));
  BookmarkService bookmarks(db.get());
  ODR_EXPECT(bookmarks.Root()->children.size() == 2);  // Bar + Other.
  ODR_EXPECT(bookmarks.Root()->children[0]->id == BookmarkService::kBarId);
}

ODR_TEST(bookmarks_add_find_remove) {
  auto db = OpenFileDb(TempDb("odryss-test-bm2.db"));
  BookmarkService bookmarks(db.get());

  auto node = bookmarks.Add(BookmarkService::kBarId, "ODRYSS",
                            "https://odryss.example.org");
  ODR_EXPECT(node != nullptr);
  ODR_EXPECT(node->id > 0);
  ODR_EXPECT(bookmarks.FindByUrl("https://odryss.example.org") != nullptr);

  ODR_EXPECT(bookmarks.Remove(node->id));
  ODR_EXPECT(bookmarks.FindByUrl("https://odryss.example.org") == nullptr);
}

ODR_TEST(bookmarks_persist_across_reopen) {
  const std::string path = TempDb("odryss-test-bm3.db");
  {
    std::remove(path.c_str());
    std::remove((path + "-wal").c_str());
    std::remove((path + "-shm").c_str());
    auto db = std::make_unique<Database>();
    ODR_EXPECT(db->Open(path));
    ODR_EXPECT(db->Migrate());
    BookmarkService bookmarks(db.get());
    bookmarks.Add(BookmarkService::kOtherId, "Persisted", "https://p.example.com");
  }
  // Reopen WITHOUT deleting: the point of the test.
  auto db2 = std::make_unique<Database>();
  ODR_EXPECT(db2->Open(path));
  ODR_EXPECT(db2->Migrate());
  BookmarkService bookmarks(db2.get());
  ODR_EXPECT(bookmarks.FindByUrl("https://p.example.com") != nullptr);
  std::remove(path.c_str());
  std::remove((path + "-wal").c_str());
  std::remove((path + "-shm").c_str());
}

ODR_TEST(bookmarks_search_and_folders) {
  auto db = OpenFileDb(TempDb("odryss-test-bm4.db"));
  BookmarkService bookmarks(db.get());
  auto folder = bookmarks.AddFolder(BookmarkService::kOtherId, "Docs");
  ODR_EXPECT(folder != nullptr);
  bookmarks.Add(folder->id, "Spec", "https://spec.example.com/doc");
  ODR_EXPECT(bookmarks.Search("spec").size() == 1);
  ODR_EXPECT(bookmarks.Search("nomatch-xyz").empty());
}

ODR_TEST(bookmarks_export_import) {
  auto db = OpenFileDb(TempDb("odryss-test-bm5.db"));
  BookmarkService bookmarks(db.get());
  bookmarks.Add(BookmarkService::kBarId, "A", "https://a.example.com");
  std::string json = bookmarks.ExportJson();

  auto db2 = std::make_unique<Database>();
  ODR_EXPECT(db2->Open(":memory:"));
  ODR_EXPECT(db2->Migrate());
  BookmarkService fresh(db2.get());
  int imported = fresh.ImportJson(json);
  ODR_EXPECT(imported > 0);
  ODR_EXPECT(fresh.FindByUrl("https://a.example.com") != nullptr);
}

}  // namespace odr
