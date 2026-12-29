#include "item_model.h"
#include "icon_cache.h"
#include "utils.h"
#include <algorithm>
#include <cmath>

namespace {
static void advanceSpinner(QString &text) {
  int spinnerPos = (int)((size_t)text.length() - 2);
  QChar current = text[spinnerPos];
  static const QChar spinner[] = {'-', '\\', '|', '/'};
  size_t spinnerCount = sizeof(spinner) / sizeof(*spinner);
  const QChar *found = std::find(spinner, spinner + spinnerCount, current);
  size_t idx = found - spinner;
  size_t next = idx == spinnerCount - 1 ? 0 : idx + 1;
  text[spinnerPos] = spinner[next];
}

QString getNiceSize(quint64 size) {
  static const char *units[] = {"B", "KiB", "MiB", "GiB", "TiB", "PiB", "EiB"};
  int unit = 0;
  double value = size;
  while (value >= 1024 && unit < 6) {
    value /= 1024;
    ++unit;
  }
  return QString::number(value, 'f', value == std::floor(value) ? 0 : 1) +
         ' ' + units[unit];
}
} // namespace

class ItemSorter {
public:
  ItemSorter(const QCollator &compare, int column, Qt::SortOrder order)
      : mCompare(compare), mColumn(column), mOrder(order) {}

  bool operator()(const Item *a, const Item *b) const {
    switch (mColumn) {
    case 0:
      if (a->isFolder != b->isFolder) {
        return a->isFolder;
      }
      return mOrder == Qt::AscendingOrder
                 ? mCompare.compare(a->name, b->name) < 0
                 : mCompare.compare(b->name, a->name) < 0;

    case 1:
      if (a->isFolder != b->isFolder) {
        return a->isFolder;
      }
      if (a->size == b->size) {
        return mOrder == Qt::AscendingOrder
                   ? mCompare.compare(a->name, b->name) < 0
                   : mCompare.compare(b->name, a->name) < 0;
      }
      return mOrder == Qt::AscendingOrder ? a->size < b->size
                                          : b->size < a->size;

    case 2:
      if (a->isFolder != b->isFolder) {
        return a->isFolder;
      }
      if (a->modified == b->modified) {
        return mOrder == Qt::AscendingOrder
                   ? mCompare.compare(a->name, b->name) < 0
                   : mCompare.compare(b->name, a->name) < 0;
      }
      return mOrder == Qt::AscendingOrder ? a->modified < b->modified
                                          : b->modified < a->modified;

    case 3:
      if (a->isFolder != b->isFolder) {
        return a->isFolder;
      }
      if (a->storageClass == b->storageClass) {
        return mOrder == Qt::AscendingOrder
                   ? mCompare.compare(a->name, b->name) < 0
                   : mCompare.compare(b->name, a->name) < 0;
      }
      return mOrder == Qt::AscendingOrder
                 ? mCompare.compare(a->storageClass, b->storageClass) < 0
                 : mCompare.compare(b->storageClass, a->storageClass) < 0;
    }
    Q_ASSERT(false);
    return false;
  }

private:
  const QCollator &mCompare;
  int mColumn;
  Qt::SortOrder mOrder;
};

ItemModel::ItemModel(IconCache *icons, const QString &remote, QObject *parent)
    : QAbstractItemModel(parent), mRemote(remote),
      mFixedFont(QFontDatabase::systemFont(QFontDatabase::FixedFont)) {
  QStyle *style = qApp->style();
  mDriveIcon = style->standardIcon(QStyle::SP_DriveNetIcon);
  mFolderIcon = style->standardIcon(QStyle::SP_DirIcon);
  mFileIcon = style->standardIcon(QStyle::SP_FileIcon);

  auto settings = GetSettings();
  mFolderIcons = settings->value("Settings/showFolderIcons", true).toBool();
  mFileIcons = settings->value("Settings/showFileIcons", true).toBool();

  mCollator.setNumericMode(true);
  mRoot = new Item();
  mRoot->isFolder = true;
  mRoot->state = Item::Ready;

  QObject::connect(this, &ItemModel::getIcon, icons, &IconCache::getIcon);
  QObject::connect(icons, &IconCache::iconReady, this,
                   [this](const QString &ext, const QIcon &icon) {
                     if (mLoadedIcons.contains(ext)) {
                       mLoadedIcons.insert(ext, icon);
                       emit iconsChanged();
                     }
                   });
}

ItemModel::~ItemModel() { delete mRoot; }

const QDir &ItemModel::path(const QModelIndex &index) const {
  return get(index)->path;
}

bool ItemModel::isLoading(const QModelIndex &index) const {
  return get(index)->parent->isLoading();
}

void ItemModel::refresh(const QModelIndex &index, bool details) {
  Item *item = get(index);
  Item *folderItem = item->isFolder ? item : item->parent;
  if (folderItem->isLoading()) {
    return;
  }
  load(item->isFolder ? index : index.parent(), folderItem, details);
}

void ItemModel::rename(const QModelIndex &index, const QString &name) {
  Item *item = get(index);
  mSorted = false;
  item->name = name;
  item->path.setPath(item->parent->path.filePath(item->name));
  emit dataChanged(index, index, QVector<int>{Qt::DisplayRole});
}

bool ItemModel::isTopLevel(const QModelIndex &index) const {
  return get(index)->parent == mRoot;
}

bool ItemModel::isFolder(const QModelIndex &index) const {
  return get(index)->isFolder;
}

QModelIndex ItemModel::addRoot(const QString &name, const QString &path) {
  emit layoutAboutToBeChanged();

  Item *item = new Item();
  item->isFolder = true;
  mSorted = mSorted && mRoot->childs.isEmpty();
  item->name = name;
  item->path.setPath(path);
  item->parent = mRoot;
  mRoot->childs.append(item);

  emit layoutChanged();

  return createIndex(item->num(), 0, item);
}

QModelIndex ItemModel::index(int row, int column,
                             const QModelIndex &parent) const {
  if (!hasIndex(row, column, parent)) {
    return QModelIndex();
  }

  Item *item = get(parent);
  return createIndex(row, column, item->childs[row]);
}

QModelIndex ItemModel::parent(const QModelIndex &index) const {
  if (!index.isValid()) {
    return QModelIndex();
  }

  Item *child = get(index);
  if (child->parent == mRoot) {
    return QModelIndex();
  }

  return createIndex(child->parent->num(), 0, child->parent);
}

bool ItemModel::hasChildren(const QModelIndex &parent) const {
  Item *item = get(parent);
  if (item->isFolder) {
    if (item->state == Item::Ready) {
      return !item->childs.isEmpty();
    }
    return true;
  }
  return false;
}

int ItemModel::rowCount(const QModelIndex &parent) const {
  Item *item = get(parent);
  if (item->isFolder) {
    if (item->state == Item::Unknown) {
      const_cast<ItemModel *>(this)->load(parent, item);
    }
  }
  return item->childs.count();
}

int ItemModel::columnCount(const QModelIndex &parent) const {
  Q_UNUSED(parent);
  return 4;
}

void ItemModel::sort(int column, Qt::SortOrder order) {
  const bool reverse = mSorted && column == mSortColumn && order != mSortOrder;
  mSortColumn = column;
  mSortOrder = order;
  sort(QModelIndex(), mRoot, reverse);
  mSorted = true;
}

QVariant ItemModel::data(const QModelIndex &index, int role) const {
  if (!index.isValid()) {
    return QVariant();
  }

  const Item *item = get(index);

  if (role == Qt::DecorationRole && index.column() == 0) {
    if (item->state == Item::Special) {
      return QIcon();
    }

    if (item->isFolder) {
      if (mFolderIcons) {
        return item->parent == mRoot ? mDriveIcon : mFolderIcon;
      }
      return QIcon();
    }

    if (mFileIcons) {
      QString ext = QFileInfo(item->name).suffix();
      auto it = mLoadedIcons.find(ext);
      if (it == mLoadedIcons.end()) {
        return mFileIcon;
      }

      return it.value();
    }

    return QIcon();
  }

  if (role == Qt::ToolTipRole && item->state == Item::Special) {
    return item->name;
  }
  if (role == Qt::TextAlignmentRole) {
    if (index.column() == 1) {
      return Qt::AlignRight + Qt::AlignVCenter;
    }
    return QVariant();
  }

  if (role == Qt::DisplayRole) {
    switch (index.column()) {
    case 0:
      return item->name;
    case 1:
      if (item->isFolder || item->state == Item::Special) {
        return QString();
      } else {
        return getNiceSize(item->size);
      }
    case 2:
      return item->modified;
    case 3:
      if (item->isFolder || item->state == Item::Special) {
        return QString();
      }
      return item->storageClass;
    }
    Q_ASSERT(false);
  }
  return QVariant();
}

QVariant ItemModel::headerData(int section, Qt::Orientation orientation,
                               int role) const {
  if (orientation == Qt::Horizontal && role == Qt::DisplayRole) {
    switch (section) {
    case 0:
      return tr("Name");
    case 1:
      return tr("Size");
    case 2:
      return tr("Modified");
    case 3:
      return tr("Storage class");
    }
  }

  return QVariant();
}

bool ItemModel::removeRows(int row, int count, const QModelIndex &parent) {
  if (!hasIndex(row, 0, parent)) {
    return false;
  }

  Item *item = get(parent);
  if (row + count > item->childs.count()) {
    return false;
  }

  emit beginRemoveRows(parent, row, row + count - 1);

  for (int i = row; i < row + count; i++) {
    Item *node = item->childs.at(i);
    if (node->isLoading()) {
      node->isDeleted = true;
    } else {
      delete node;
    }
  }
  item->childs.remove(row, count);

  emit endRemoveRows();

  return true;
}

Qt::ItemFlags ItemModel::flags(const QModelIndex &index) const {
  Qt::ItemFlags defaultFlags = QAbstractItemModel::flags(index);

  if (!index.isValid()) {
    return defaultFlags;
  }

  if (get(index)->state == Item::Special) {
    return Qt::NoItemFlags;
  }
  return Qt::ItemIsDropEnabled | defaultFlags;
}

bool ItemModel::canDropMimeData(const QMimeData *data, Qt::DropAction action,
                                int row, int column,
                                const QModelIndex &parent) const {
  Q_UNUSED(row);
  Q_UNUSED(column);
  Q_UNUSED(parent);

  if (action != Qt::CopyAction && action != Qt::MoveAction) {
    return false;
  }

  if (!data->hasUrls()) {
    return false;
  }

  auto urls = data->urls();
  if (urls.count() == 1) {
    return urls.front().isLocalFile();
  }

  return false;
}

bool ItemModel::dropMimeData(const QMimeData *data, Qt::DropAction action,
                             int row, int column, const QModelIndex &parent) {
  if (!canDropMimeData(data, action, row, column, parent)) {
    return false;
  }

  QDir path = QDir(data->urls().front().toLocalFile());
  Item *item = get(parent);

  emit drop(path, item->isFolder ? parent : parent.parent());

  return false;
}

Item *ItemModel::get(const QModelIndex &index) const {
  return index.isValid() ? static_cast<Item *>(index.internalPointer()) : mRoot;
}

void ItemModel::load(const QPersistentModelIndex &parentIndex, Item *parent,
                     bool details) {
  auto lsl = new QProcess(this);
  details = details || parent->details;
  const bool fast = mFastS3 && !details;

  Item *loading = new Item();
  loading->state = Item::Special;
  loading->name = "... loading [-]";
  loading->parent = parent;

  QTimer *timer = new QTimer(this);

  QObject::connect(timer, &QTimer::timeout, this, [=]() {
    advanceSpinner(loading->name);
    auto loadingIndex = createIndex(loading->num(), 0, loading);
    emit dataChanged(loadingIndex, loadingIndex, QVector<int>{Qt::DisplayRole});
  });

  auto finish = [=](int code, QProcess::ExitStatus status) {
    lsl->deleteLater();
    parent->state = Item::Ready;
    timer->stop();
    timer->deleteLater();

    if (parent->isDeleted) {
      delete parent;
      return;
    }

    QString error;
    QJsonParseError parseError;
    const auto document =
        QJsonDocument::fromJson(lsl->readAllStandardOutput(), &parseError);
    if (code != 0 || status != QProcess::NormalExit) {
      error = QString::fromUtf8(lsl->readAllStandardError()).trimmed();
      if (error.isEmpty()) {
        error = lsl->errorString();
      }
    } else if (!document.isArray()) {
      error = parseError.error == QJsonParseError::NoError
                  ? tr("Expected a listing array") : parseError.errorString();
    }
    if (!error.isEmpty()) {
      mSorted = false;
      loading->name = tr("Loading failed: %1").arg(error);
      auto index = createIndex(loading->num(), 0, loading);
      emit dataChanged(index, index, QVector<int>{Qt::DisplayRole});
      return;
    }

    parent->details = details;
    QHash<QPair<QString, bool>, int> existing;
    existing.reserve(parent->childs.size());
    for (int i = 0; i < parent->childs.count(); i++) {
      if (parent->childs[i] != loading) {
        existing.insert(qMakePair(parent->childs[i]->name, parent->childs[i]->isFolder), i);
      }
    }

    QVector<Item *> todo;

    bool modified = false;
    for (const auto &value : document.array()) {
      const auto object = value.toObject();
      const QString name = object.value("Name").toString();
      const bool folder = object.value("IsDir").toBool();
      auto it = existing.find(qMakePair(name, folder));
      Item *item = it == existing.end() ? new Item() : parent->childs[it.value()];
      const auto oldTime = item->modified;
      const auto oldSize = item->size;
      const auto oldClass = item->storageClass;
      item->parent = parent;
      item->name = name;
      item->isFolder = folder;
      item->modified = object.value("ModTime").toString().left(19);
      item->modified.replace('T', ' ');
      if (!item->isFolder) {
        item->size = object.value("Size").toVariant().toULongLong();
        item->storageClass = object.value("Metadata").toObject().value("tier").toString();
        if (item->storageClass.isEmpty()) {
          item->storageClass = object.value("Tier").toString();
        }
      }
      if (it == existing.end()) {
        item->path.setPath(parent->path.filePath(item->name));
        if (!item->isFolder && mFileIcons) {
          QString ext = QFileInfo(item->name).suffix();
          if (!mLoadedIcons.contains(ext)) {
            mLoadedIcons.insert(ext, mFileIcon);
            emit getIcon(item->name);
          }
        }
        todo.append(item);
      } else {
        if (oldTime != item->modified || oldSize != item->size ||
            oldClass != item->storageClass) {
          modified = true;
          emit dataChanged(createIndex(it.value(), 0, item),
                           createIndex(it.value(), 3, item), {Qt::DisplayRole});
        }
        existing.erase(it);
      }
    }

    // Remove contiguous ranges from the end so surviving indices stay valid.
    int end = parent->childs.size();
    for (int i = end - 1; i >= 0; --i) {
      const auto child = parent->childs[i];
      if (child != loading && !existing.contains(qMakePair(child->name, child->isFolder))) {
        if (end > i + 1) {
          removeRows(i + 1, end - i - 1, parentIndex);
        }
        end = i;
      }
    }
    if (end > 0) {
      removeRows(0, end, parentIndex);
    }

    if (!todo.isEmpty()) {
      modified = true;
      emit beginInsertRows(parentIndex, parent->childs.count(),
                           parent->childs.count() + todo.count() - 1);
      parent->childs += todo;
      emit endInsertRows();
    }

    if (modified) {
      sort(parentIndex, parent);
    }
  };

  connect(lsl, static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
                   &QProcess::finished), this, finish);
  connect(lsl, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError e) {
    if (e == QProcess::FailedToStart) {
      finish(-1, QProcess::CrashExit);
    }
  });

  parent->state = Item::Loading;
  for (int i = parent->childs.size() - 1; i >= 0; --i) {
    if (parent->childs[i]->state == Item::Special) {
      removeRows(i, 1, parentIndex);
    }
  }
  beginInsertRows(parentIndex, 0, 0);
  parent->childs.prepend(loading);
  endInsertRows();
  timer->start(100);
  UseRclonePassword(lsl);
  QStringList args;
  args << "lsjson" << GetRcloneConf() << GetDriveSharedWithMe() << GetShowHidden()
       << "--max-depth" << "1" << "--no-mimetype";
  if (fast) {
    args << "--use-server-modtime";
  } else {
    args << "--metadata";
  }
  args << GetDefaultRcloneOptionsList() << mRemote + ":" + parent->path.path();
  lsl->start(GetRclone(), args, QIODevice::ReadOnly);
}

void ItemModel::sortRecursive(Item *item, const ItemSorter &sorter, bool reverse) {
  auto &rows = item->childs;
  if (!reverse || item->isLoading()) {
    std::sort(rows.begin(), rows.end(), sorter);
  }
  const auto files = std::partition_point(rows.begin(), rows.end(),
                                          [](Item *row) { return row->isFolder; });
  if (reverse && !item->isLoading()) {
    // Both directions keep folders first and reverse the name tie-breaker.
    std::reverse(rows.begin(), files);
    std::reverse(files, rows.end());
  }
  for (auto it = rows.begin(); it != files; ++it) {
    if (!(*it)->childs.isEmpty()) {
      sortRecursive(*it, sorter, reverse);
    }
  }
}

void ItemModel::sort(const QModelIndex &parent, Item *item, bool reverse) {
  if (item->childs.isEmpty()) {
    return;
  }

  QList<QPersistentModelIndex> parents;
  parents << parent;
  emit layoutAboutToBeChanged(parents, QAbstractItemModel::VerticalSortHint);

  QModelIndexList oldList = persistentIndexList();
  ItemSorter sorter(mCollator, mSortColumn, mSortOrder);
  if (item == mRoot) {
    sortRecursive(item, sorter, reverse);
  } else if (!std::is_sorted(item->childs.begin(), item->childs.end(), sorter)) {
    std::sort(item->childs.begin(), item->childs.end(), sorter);
  }

  QModelIndexList newList;
  newList.reserve(oldList.size());
  for (const auto &index : oldList) {
    Item *child = get(index);
    const auto &siblings = child->parent->childs;
    int row = index.row();
    if (siblings.at(row) != child) {
      if (reverse && !child->parent->isLoading()) {
        // Mirror within the folder or file group without scanning every row.
        auto split = std::partition_point(siblings.cbegin(), siblings.cend(),
                                          [](Item *i) { return i->isFolder; });
        row = int(split - siblings.cbegin()) - 1 - row;
        if (!child->isFolder) {
          row += siblings.size();
        }
      } else {
        row = child->num();
      }
    }
    newList.append(createIndex(row, index.column(), child));
  }

  changePersistentIndexList(oldList, newList);

  emit layoutChanged(parents, QAbstractItemModel::VerticalSortHint);
}
