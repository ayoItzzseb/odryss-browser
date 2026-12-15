// ODRYSS - Bookmark service implementation.
#include "bookmarks/bookmark_service.h"

#include <algorithm>
#include <ctime>
#include <functional>
#include <map>

#include "storage/database.h"
#include "util/json.h"
#include "util/strings.h"

namespace odr {

namespace {

int64_t NowMs() {
  return static_cast<int64_t>(std::time(nullptr)) * 1000;
}

json::ValuePtr NodeToJson(const BookmarkService::NodePtr& node) {
  auto obj = json::Value::Object();
  obj->Set("id", json::MakeInt(node->id));
  obj->Set("type", json::MakeInt(node->IsFolder() ? 0 : 1));
  obj->Set("parentId", json::MakeInt(node->parent_id));
  obj->Set("title", json::MakeString(node->title));
  obj->Set("url", json::MakeString(node->url));
  obj->Set("position", json::MakeInt(node->position));
  if (node->IsFolder()) {
    auto children = json::Value::Array();
    for (const auto& c : node->children) {
      children->Push(NodeToJson(c));
    }
    obj->Set("children", children);
  }
  return obj;
}

}  // namespace

BookmarkService::BookmarkService(Database* db) : db_(db) {
  root_ = std::make_shared<Node>();
  root_->id = kRootId;
  root_->type = NodeType::kFolder;
  root_->title = "root";
  LoadFromDb();
  EnsureDefaults();
}

void BookmarkService::EnsureDefaults() {
  if (root_->children.empty() && db_) {
    auto stmt = db_->Prepare("SELECT COUNT(*) FROM bookmarks");
    stmt.Step();
    int64_t count = stmt.ColumnInt(0);
    if (count == 0) {
      int64_t now = NowMs();
      auto bar = MakeNode(kBarId, NodeType::kFolder, kRootId, "Bookmarks Bar",
                          "", 0, now, now);
      auto other = MakeNode(kOtherId, NodeType::kFolder, kRootId, "Other", "",
                            1, now, now);
      root_->children.push_back(bar);
      root_->children.push_back(other);
      PersistInsert(bar);
      PersistInsert(other);
    }
  }
}

BookmarkService::NodePtr BookmarkService::MakeNode(
    int64_t id, NodeType type, int64_t parent_id, const std::string& title,
    const std::string& url, int position, int64_t created_ms,
    int64_t updated_ms) const {
  auto node = std::make_shared<Node>();
  node->id = id;
  node->type = type;
  node->parent_id = parent_id;
  node->title = title;
  node->url = url;
  node->position = position;
  node->created_ms = created_ms;
  node->updated_ms = updated_ms;
  return node;
}

void BookmarkService::LoadFromDb() {
  if (!db_) return;
  // Collect rows into a map, then link parents.
  std::map<int64_t, NodePtr> nodes;
  auto stmt = db_->Prepare(
      "SELECT id, type, parent_id, title, url, position, created_ms, "
      "updated_ms FROM bookmarks ORDER BY position ASC, id ASC");
  while (stmt.Step() == 100) {
    auto node = MakeNode(
        stmt.ColumnInt(0),
        stmt.ColumnInt(1) == 0 ? NodeType::kFolder : NodeType::kUrl,
        stmt.ColumnIsNull(2) ? kRootId : stmt.ColumnInt(2), stmt.ColumnText(3),
        stmt.ColumnText(4), static_cast<int>(stmt.ColumnInt(5)),
        stmt.ColumnInt(6), stmt.ColumnInt(7));
    nodes[node->id] = node;
  }
  root_->children.clear();
  for (auto& [id, node] : nodes) {
    if (node->parent_id == kRootId) {
      root_->children.push_back(node);
    } else {
      auto it = nodes.find(node->parent_id);
      if (it != nodes.end()) {
        it->second->children.push_back(node);
      } else {
        node->parent_id = kRootId;
        root_->children.push_back(node);
      }
    }
  }
}

void BookmarkService::PersistInsert(const NodePtr& node) {
  if (!db_) return;
  auto stmt = db_->Prepare(
      "INSERT INTO bookmarks(id, type, parent_id, title, url, position, "
      "created_ms, updated_ms) VALUES(?,?,?,?,?,?,?,?)");
  stmt.Bind(1, node->id);
  stmt.Bind(2, static_cast<int64_t>(node->type));
  if (node->parent_id == kRootId) stmt.BindNull(3);
  else stmt.Bind(3, node->parent_id);
  stmt.Bind(4, node->title);
  stmt.Bind(5, node->url);
  stmt.Bind(6, static_cast<int64_t>(node->position));
  stmt.Bind(7, node->created_ms);
  stmt.Bind(8, node->updated_ms);
  stmt.Step();
}

void BookmarkService::PersistUpdate(const NodePtr& node) {
  if (!db_) return;
  auto stmt = db_->Prepare(
      "UPDATE bookmarks SET parent_id=?, title=?, url=?, position=?, "
      "updated_ms=? WHERE id=?");
  if (node->parent_id == kRootId) stmt.BindNull(1);
  else stmt.Bind(1, node->parent_id);
  stmt.Bind(2, node->title);
  stmt.Bind(3, node->url);
  stmt.Bind(4, static_cast<int64_t>(node->position));
  stmt.Bind(5, node->updated_ms);
  stmt.Bind(6, node->id);
  stmt.Step();
}

void BookmarkService::PersistDelete(int64_t id) {
  if (!db_) return;
  // Cascade delete children by walking the tree first.
  std::vector<int64_t> to_delete{id};
  auto stmt = db_->Prepare("SELECT id FROM bookmarks WHERE parent_id=?");
  while (to_delete.size() < 100000) {
    std::vector<int64_t> next;
    for (int64_t pid : to_delete) {
      stmt.Reset();
      stmt.Bind(1, pid);
      while (stmt.Step() == 100) {
        next.push_back(stmt.ColumnInt(0));
      }
    }
    if (next.empty()) break;
    for (int64_t id2 : next) to_delete.push_back(id2);
  }
  for (int64_t id2 : to_delete) {
    auto del = db_->Prepare("DELETE FROM bookmarks WHERE id=?");
    del.Bind(1, id2);
    del.Step();
  }
}

BookmarkService::NodePtr BookmarkService::FindNode(NodePtr node, int64_t id) {
  if (node->id == id) return node;
  for (const auto& c : node->children) {
    auto found = FindNode(c, id);
    if (found) return found;
  }
  return nullptr;
}

BookmarkService::NodePtr BookmarkService::Add(int64_t parent_id,
                                              const std::string& title,
                                              const std::string& url) {
  if (url.empty()) return nullptr;
  auto parent = FindNode(root_, parent_id);
  if (!parent || !parent->IsFolder()) return nullptr;
  auto node = MakeNode(0, NodeType::kUrl, parent->id, title.empty() ? url : title,
                       url, static_cast<int>(parent->children.size()), NowMs(),
                       NowMs());
  if (db_) {
    auto stmt = db_->Prepare(
        "INSERT INTO bookmarks(type, parent_id, title, url, position, "
        "created_ms, updated_ms) VALUES(1,?,?,?,?,?,?)");
    if (node->parent_id == kRootId) stmt.BindNull(1);
    else stmt.Bind(1, node->parent_id);
    stmt.Bind(2, node->title);
    stmt.Bind(3, node->url);
    stmt.Bind(4, static_cast<int64_t>(node->position));
    stmt.Bind(5, node->created_ms);
    stmt.Bind(6, node->updated_ms);
    stmt.Step();
    node->id = db_->QueryInt("SELECT last_insert_rowid()");
  }
  parent->children.push_back(node);
  return node;
}

BookmarkService::NodePtr BookmarkService::AddFolder(int64_t parent_id,
                                                    const std::string& title) {
  auto parent = FindNode(root_, parent_id);
  if (!parent || !parent->IsFolder()) return nullptr;
  auto node = MakeNode(0, NodeType::kFolder, parent->id,
                       title.empty() ? "New folder" : title, "",
                       static_cast<int>(parent->children.size()), NowMs(),
                       NowMs());
  if (db_) {
    auto stmt = db_->Prepare(
        "INSERT INTO bookmarks(type, parent_id, title, url, position, "
        "created_ms, updated_ms) VALUES(0,?,?,?,?,?,?)");
    if (node->parent_id == kRootId) stmt.BindNull(1);
    else stmt.Bind(1, node->parent_id);
    stmt.Bind(2, node->title);
    stmt.Bind(3, node->url);
    stmt.Bind(4, static_cast<int64_t>(node->position));
    stmt.Bind(5, node->created_ms);
    stmt.Bind(6, node->updated_ms);
    stmt.Step();
    node->id = db_->QueryInt("SELECT last_insert_rowid()");
  }
  parent->children.push_back(node);
  return node;
}

bool BookmarkService::Update(int64_t id, const std::string& title,
                             const std::string& url) {
  auto node = FindNode(root_, id);
  if (!node || node->id == kRootId) return false;
  if (!title.empty()) node->title = title;
  if (node->IsUrl() && !url.empty()) node->url = url;
  node->updated_ms = NowMs();
  PersistUpdate(node);
  return true;
}

bool BookmarkService::RemoveFromParent(NodePtr parent, int64_t id) {
  for (auto it = parent->children.begin(); it != parent->children.end(); ++it) {
    if ((*it)->id == id) {
      parent->children.erase(it);
      return true;
    }
  }
  return false;
}

bool BookmarkService::Remove(int64_t id) {
  if (id == kRootId || id == kBarId || id == kOtherId) return false;
  auto node = FindNode(root_, id);
  if (!node) return false;
  auto parent = FindNode(root_, node->parent_id);
  if (parent) {
    RemoveFromParent(parent, id);
  }
  PersistDelete(id);
  return true;
}

bool BookmarkService::Move(int64_t id, int64_t new_parent_id, int position) {
  auto node = FindNode(root_, id);
  auto new_parent = FindNode(root_, new_parent_id);
  if (!node || !new_parent || !new_parent->IsFolder()) return false;
  // Prevent moving a folder into itself.
  auto check = new_parent;
  while (check) {
    if (check->id == node->id) return false;
    auto parent = FindNode(root_, check->parent_id);
    check = (check->id == kRootId) ? nullptr : parent;
  }
  auto old_parent = FindNode(root_, node->parent_id);
  if (old_parent) RemoveFromParent(old_parent, id);
  node->parent_id = new_parent->id;
  int pos = position < 0 || position > static_cast<int>(new_parent->children.size())
                ? static_cast<int>(new_parent->children.size())
                : position;
  node->position = pos;
  new_parent->children.insert(new_parent->children.begin() + pos, node);
  node->updated_ms = NowMs();
  PersistUpdate(node);
  return true;
}

BookmarkService::NodePtr BookmarkService::FindByUrl(const std::string& url) {
  // Walk bar subtree first so the star state matches the visible bar.
  std::vector<NodePtr> order;
  std::function<void(NodePtr)> walk = [&](NodePtr n) {
    order.push_back(n);
    for (const auto& c : n->children) walk(c);
  };
  // Order: bar subtree, then other subtree.
  std::vector<NodePtr> roots;
  for (const auto& c : root_->children) {
    if (c->id == kBarId) roots.push_back(c);
  }
  for (const auto& c : root_->children) {
    if (c->id != kBarId) roots.push_back(c);
  }
  for (const auto& r : roots) {
    order.clear();
    walk(r);
    for (const auto& n : order) {
      if (n->IsUrl() && n->url == url) return n;
    }
  }
  return nullptr;
}

std::vector<BookmarkService::NodePtr> BookmarkService::Search(
    const std::string& query, size_t limit) {
  std::vector<NodePtr> out;
  std::string q = AsciiLower(Trim(query));
  if (q.empty()) return out;
  std::function<void(NodePtr)> walk = [&](NodePtr n) {
    if (out.size() >= limit) return;
    if (n->IsUrl() &&
        (AsciiLower(n->title).find(q) != std::string::npos ||
         AsciiLower(n->url).find(q) != std::string::npos)) {
      out.push_back(n);
    }
    for (const auto& c : n->children) walk(c);
  };
  for (const auto& c : root_->children) walk(c);
  return out;
}

std::vector<BookmarkService::NodePtr> BookmarkService::Recent(size_t limit) {
  std::vector<NodePtr> out;
  std::function<void(NodePtr)> walk = [&](NodePtr n) {
    if (n->IsUrl()) out.push_back(n);
    for (const auto& c : n->children) walk(c);
  };
  for (const auto& c : root_->children) walk(c);
  std::sort(out.begin(), out.end(),
            [](const NodePtr& a, const NodePtr& b) {
              return a->created_ms > b->created_ms;
            });
  if (out.size() > limit) out.resize(limit);
  return out;
}

std::string BookmarkService::ExportJson() const {
  auto root = json::Value::Object();
  root->Set("format", json::MakeString("odryss-bookmarks"));
  root->Set("version", json::MakeInt(1));
  auto children = json::Value::Array();
  for (const auto& c : root_->children) {
    children->Push(NodeToJson(c));
  }
  root->Set("children", children);
  return root->SerializePretty();
}

int BookmarkService::ImportJson(const std::string& json) {
  auto value = json::Value::Parse(json);
  if (!value || !value->IsObject()) return 0;
  int imported = 0;
  std::function<int(NodePtr, json::ValuePtr)> importTree =
      [&](NodePtr parent, json::ValuePtr node) -> int {
    int count = 0;
    int type = node->Get("type")->AsInt(1);
    std::string title = node->Get("title")->AsString("");
    if (type == 0) {
      auto folder = AddFolder(parent->id, title);
      if (!folder) return count;
      ++count;
      auto children = node->Get("children");
      for (size_t i = 0; i < children->Size(); ++i) {
        count += importTree(folder, children->At(i));
      }
    } else {
      std::string url = node->Get("url")->AsString("");
      if (url.empty()) return count;
      if (Add(parent->id, title, url)) ++count;
    }
    return count;
  };
  auto children = value->Get("children");
  for (size_t i = 0; i < children->Size(); ++i) {
    imported += importTree(root_, children->At(i));
  }
  return imported;
}

}  // namespace odr
