#include "icon_cache.h"
#if defined(Q_OS_MACOS)
#include "osx_helper.h"
#endif

IconCache::IconCache(QObject *parent) : QObject(parent) {
  mFileIcon = QFileIconProvider().icon(QFileIconProvider::File);

#if defined(Q_OS_WIN32)
  CoInitializeEx(NULL, COINIT_MULTITHREADED);
#endif

  mThread.start();
  moveToThread(&mThread);
}

IconCache::~IconCache() {
  mThread.quit();
  mThread.wait();

#if defined(Q_OS_WIN32)
  CoUninitialize();
#endif
}

void IconCache::getIcon(const QString &name) {
  QString ext = QFileInfo(name).suffix();
  QIcon icon;
  auto it = mIcons.find(ext);
  if (it == mIcons.end()) {
#if defined(Q_OS_WIN32)
    SHFILEINFOW info;
    if (SHGetFileInfoW(reinterpret_cast<LPCWSTR>(("dummy." + ext).utf16()),
                       FILE_ATTRIBUTE_NORMAL, &info, sizeof(info),
                       SHGFI_ICON | SHGFI_USEFILEATTRIBUTES) &&
        info.hIcon) {
      icon = QtWin::fromHICON(info.hIcon);
      DestroyIcon(info.hIcon);
    }
#elif defined(Q_OS_MACOS)
    icon = osxGetIcon(ext.toUtf8().constData());
#else
    QMimeType mime = mMimeDatabase.mimeTypeForFile(
        name, QMimeDatabase::MatchExtension);
    if (mime.isValid()) {
      icon = QIcon::fromTheme(mime.iconName());
    }
#endif
    if (icon.isNull()) {
      icon = mFileIcon;
    }
    mIcons.insert(ext, icon);
  } else {
    icon = it.value();
  }

  emit iconReady(ext, icon);
}
