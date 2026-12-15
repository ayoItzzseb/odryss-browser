// ODRYSS - Bookmark service.
//
// In-memory tree backed by SQLite. Root structure:
//   root
//   +-- Bookmarks Bar   (fixed id 1, shown in the bar)
//   +-- Other           (fixed id 2)
#ifndef ODRYSS_BOOKMARKS_BOOKMARK_SERVICE_H_
#define ODRYSS_BOOKMARKS_BOOKMARK_SERVICE_H_

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace odr {

class Database;

class BookmarkService {
 public:
  enum class NodeType { kFolder = 0, kUrl = 1 };
  static constexpr int64_t kRootId = 0;
  static constexpr int64_t kBarId = 1;
  static constexpr int64_t kOtherId = 2;

  struct Node {
    int64_t id = 0;
    NodeType type = NodeType::kUrl;
    int64_t parent_id = kRootId;
    std::string title;
    std::string url;
    int position = 0;
    int64_t created_ms = 0;
    int64_t updated_ms = 0;
    std::vector<std::shared_ptr<Node>> children;

    bool IsFolder() const { return type == NodeType::kFolder; }
    bool IsUrl() const { return type == NodeType::kUrl; }
  };

  using NodePtr = std::shared_ptr<Node>;

  explicit BookmarkService(Database* db);

  /// Root of the tree (not stored in DB; folders 1 and 2 are its children).
  NodePtr Root() { return root_; }

  /// Adds a bookmark. Returns the node, or nullptr if |parent_id| is not a
  /// folder or the URL is empty.
  NodePtr Add(int64_t parent_id, const std::string& title, const std::string& url);

  /// Adds a folder. Returns the node, or nullptr for invalid parent.
  NodePtr AddFolder(int64_t parent_id, const std::string& title);

  /// Updates title and/or url. Empty strings keep the old values.
  bool Update(int64_t id, const std::string& title, const std::string& url);

  /// Removes node (and its children). Returns true if removed.
  bool Remove(int64_t id);

  /// Moves a node under a new parent at a given position.
  bool Move(int64_t id, int64_t new_parent_id, int position);

  /// Finds the first bookmark with the exact URL (bar searched first).
  NodePtr FindByUrl(const std::string& url);

  /// Depth-first search over title and URL. |limit| caps results.
  std::vector<NodePtr> Search(const std::string& query, size_t limit = 50);

  /// Most recent bookmarks (by creation, newest first).
  std::vector<NodePtr> Recent(size_t limit);

  /// JSON export of the full tree (odrss bridge format).
  std::string ExportJson() const;

  /// Imports previously exported JSON. Returns number of imported entries.
  int ImportJson(const std::string& json);

  /// Creates root folders if the database is fresh.
  void EnsureDefaults();

 private:
  NodePtr FindNode(NodePtr node, int64_t id);
  bool RemoveFromParent(NodePtr parent, int64_t id);
  void PersistInsert(const NodePtr& node);
  void PersistUpdate(const NodePtr& node);
  void PersistDelete(int64_t id);
  void LoadFromDb();
  NodePtr MakeNode(int64_t id, NodeType type, int64_t parent_id,
                   const std::string& title, const std::string& url,
                   int position, int64_t created_ms, int64_t updated_ms) const;

  Database* db_;
  NodePtr root_;
  int64_t next_pos_ = 0;
};

}  // namespace odr

#endif  // ODRYSS_BOOKMARKS_BOOKMARK_SERVICE_H_
