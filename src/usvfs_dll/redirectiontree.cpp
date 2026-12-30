/*
Userspace Virtual Filesystem

Copyright (C) 2015 Sebastian Herbord. All rights reserved.

This file is part of usvfs.

usvfs is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

usvfs is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with usvfs. If not, see <http://www.gnu.org/licenses/>.
*/
#include "redirectiontree.h"
#include "stringcast.h"
#include "tree_container.h"

namespace
{

struct Replacement
{
  fs::path directory;
  std::wstring target;
};

// see keepReplacements()
std::vector<Replacement> keptReplacements;

std::wstring targetOf(const usvfs::RedirectionTree& node)
{
  return usvfs::shared::string_cast<std::wstring>(node.data().linkTarget.c_str(),
                                                  usvfs::shared::CodePage::UTF8);
}

// only the topmost replaced directories, these hide everything that is linked below
void collectReplacements(const usvfs::RedirectionTree& tree,
                         std::vector<Replacement>& output)
{
  for (auto iter = tree.filesBegin(); iter != tree.filesEnd(); ++iter) {
    const auto& node = *iter->second;
    if (node.hasFlag(usvfs::shared::FLAG_REPLACE)) {
      output.push_back({node.path(), targetOf(node)});
    } else {
      collectReplacements(node, output);
    }
  }
}

// if the path starts with the directory, move the iterator behind it and return true
bool skipDirectory(fs::path::iterator& iter, const fs::path::iterator& end,
                   const fs::path& directory)
{
  for (auto dirIter = directory.begin(); dirIter != directory.end();
       usvfs::shared::advanceIter(dirIter, directory.end())) {
    // same comparison as in the tree
    if (iter == end ||
        _stricmp(iter->string().c_str(), dirIter->string().c_str()) != 0) {
      return false;
    }
    usvfs::shared::advanceIter(iter, end);
  }
  return true;
}

// append whatever comes after the replaced directory to the link target
std::wstring resolve(fs::path target, fs::path::iterator iter,
                     const fs::path::iterator& end)
{
  for (; iter != end; usvfs::shared::advanceIter(iter, end)) {
    target /= *iter;
  }

  std::wstring result = target.make_preferred().wstring();
  if (result.size() > 3 && result.back() == L'\\') {
    // link targets end with a separator, keep it only for the root of a drive
    result.pop_back();
  }

  return result;
}

}  // namespace

std::ostream& usvfs::operator<<(std::ostream& stream, const RedirectionData& data)
{
  stream << data.linkTarget;
  return stream;
}

std::wstring usvfs::findReplacement(const RedirectionTreeContainer& table,
                                    const fs::path& path)
{
  for (const auto& kept : keptReplacements) {
    fs::path::iterator iter = path.begin();
    if (skipDirectory(iter, path.end(), kept.directory)) {
      return resolve(kept.target, iter, path.end());
    }
  }

  const RedirectionTree* tree = table.get();
  if (!tree->hasFlag(shared::FLAG_REPLACE)) {
    return {};
  }

  // the topmost replaced directory hides everything that is linked below it
  RedirectionTree::NodePtrT node;
  std::size_t depth = 0;
  tree->visitPath(path, [&](const RedirectionTree::NodePtrT& visited) {
    if (node.get() == nullptr) {
      ++depth;
      if (visited->hasFlag(shared::FLAG_REPLACE)) {
        node = visited;
      }
    }
  });

  if (node.get() == nullptr) {
    return {};
  }

  fs::path::iterator iter = path.begin();
  for (; depth > 0; --depth) {
    shared::advanceIter(iter, path.end());
  }

  return resolve(targetOf(*node), iter, path.end());
}

void usvfs::keepReplacements(const RedirectionTreeContainer& table)
{
  keptReplacements.clear();
  if (table->hasFlag(shared::FLAG_REPLACE)) {
    collectReplacements(*table.get(), keptReplacements);
  }
}
