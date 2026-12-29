#include "../src/s3_tags.cpp"

QString GetRclone() { return QString(); }
QStringList GetRcloneConf() { return QStringList(); }
void UseRclonePassword(QProcess *) {}

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  const QList<QPair<QString, QString>> cases = {
      {"a%20b", "/bucket/a%2520b"},
      {"a//b", "/bucket/a//b"},
      {"a b", "/bucket/a%20b"},
      {"中文", "/bucket/%E4%B8%AD%E6%96%87"},
      {"a%GG", "/bucket/a%25GG"},
      {"/a/", "/bucket//a/"}};
  for (const auto &test : cases) {
    const QString uri = BuildCanonicalUri("bucket", test.first);
    QUrl url("http://localhost:9000");
    url.setPath(uri, QUrl::StrictMode);
    if (uri != test.second || url.path(QUrl::FullyEncoded) != test.second) {
      qCritical() << "对象键不能被转换为另一个对象:" << test.first << uri;
      return 1;
    }
  }
  QString bucket, key, error;
  if (!SplitBucketAndKey("/bucket/a/ ", &bucket, &key, &error) ||
      bucket != "bucket" || key != "a/ ") {
    qCritical() << "对象键尾部空格必须保留";
    return 1;
  }
  qInfo() << "通过：原始对象键编码、重复斜杠、中文、空格及 URL 往返";
  return 0;
}
