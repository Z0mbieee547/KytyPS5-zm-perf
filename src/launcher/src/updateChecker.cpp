#include "updateChecker.h"

#include "forkInfo.h"
#include "kytyGitVersion.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDebug>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QString>
#include <QUrl>
#include <QWidget>

namespace {
constexpr const char* DEFAULT_FEED_URL = FORK_RELEASES_FEED_URL;
} // namespace

struct UpdateChecker::UpdateInfo {
	QString tag;
	QUrl    page_url;
	QUrl    asset_url;
	QString asset_name;
	QString error;
};

UpdateChecker::UpdateChecker(QWidget* parent): QObject(parent), m_parent(parent), m_network(this) {}

QString UpdateChecker::CurrentReleaseTag() {
	if (const QString tag = QString::fromLatin1(KYTY_RELEASE_TAG).trimmed(); !tag.isEmpty()) return tag;
	if (const QString fv = QString::fromLatin1(FORK_VERSION).trimmed(); !fv.isEmpty()) return fv;
	return QString::fromLatin1(KYTY_GIT_HASH).trimmed();
}

bool UpdateChecker::IsSupported() {
	if (FORK_RELEASES_FEED_URL[0] == '\0') return false;
#if defined(NDEBUG)
	return true;
#else
	return false;
#endif
}

UpdateChecker::UpdateInfo UpdateChecker::ParseUpdateInfo(const QByteArray& data) {
	const auto document = QJsonDocument::fromJson(data);
	if (!document.isObject()) return {{}, {}, {}, {}, tr("Invalid update feed")};
	const auto root = document.object();
	UpdateInfo info;
	info.tag      = root.value(QStringLiteral("tag_name")).toString();
	info.page_url = QUrl(root.value(QStringLiteral("html_url")).toString());
	if (info.tag.isEmpty()) info.tag = root.value(QStringLiteral("tag")).toString();

	for (const auto& item: root.value(QStringLiteral("assets")).toArray()) {
		const auto    obj  = item.toObject();
		const QString name = obj.value(QStringLiteral("name")).toString();
		const QUrl    url(obj.value(QStringLiteral("browser_download_url")).toString());
		if (!url.isValid() || url.scheme() != QStringLiteral("https")) continue;
#if defined(_WIN32)
		if (name.endsWith(QStringLiteral("-windows-x64.zip"), Qt::CaseInsensitive)) {
			info.asset_url  = url;
			info.asset_name = name;
			break;
		}
#endif
	}
	if (info.tag.isEmpty() || !info.page_url.isValid() || info.page_url.scheme() != QStringLiteral("https")) {
		info.error = tr("Incomplete update feed");
	}
	return info;
}

void UpdateChecker::Check(bool manual) {
	if (!IsSupported() || m_checking_updates) return;
	m_checking_updates = true;
	emit CheckingChanged(true);
	FetchUpdateInfo(DEFAULT_FEED_URL, manual);
}

void UpdateChecker::FetchUpdateInfo(const char* url, bool manual) {
	QNetworkRequest request(QUrl(QString::fromLatin1(url)));
	request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
	request.setRawHeader("User-Agent", "KytyPS5-zm-perf-Launcher");
	request.setRawHeader("Accept", "application/vnd.github+json");
	request.setTransferTimeout(15000);

	auto* reply = m_network.get(request);
	connect(reply, &QNetworkReply::finished, this, [this, reply, manual]() {
		UpdateInfo info;
		if (reply->error() == QNetworkReply::NoError) info = ParseUpdateInfo(reply->readAll());
		else info.error = reply->errorString();
		reply->deleteLater();
		m_checking_updates = false;
		emit CheckingChanged(false);
		ShowUpdateResult(info, manual);
	});
}
void UpdateChecker::ShowUpdateResult(const UpdateInfo& info, bool manual) {
	if (!info.error.isEmpty()) {
		qWarning() << "Could not check for updates:" << info.error;
		if (manual) QMessageBox::warning(m_parent, tr("Update Check"), tr("Could not check for updates:\n%1").arg(info.error));
		return;
	}
	const QString current_tag = CurrentReleaseTag();
	if (info.tag == current_tag) {
		if (manual) QMessageBox::information(m_parent, tr("Update Check"), tr("You are using the latest version (%1).").arg(info.tag));
		return;
	}
#if defined(_WIN32)
	if (info.asset_url.isValid()) {
		QMessageBox box(m_parent);
		box.setWindowTitle(tr("KytyPS5 Update Available"));
		box.setIcon(QMessageBox::Information);
		box.setText(tr("A new release is available.\n\nCurrent: %1\nLatest: %2\n\n"
		               "Update automatically now? (Your saves, settings, and shader cache will be preserved.)")
		                .arg(current_tag, info.tag));
		auto* update_btn = box.addButton(tr("Yes, Update Now"), QMessageBox::AcceptRole);
		auto* open_btn   = box.addButton(tr("Release Page"), QMessageBox::ActionRole);
		box.addButton(QMessageBox::Cancel);
		box.setDefaultButton(update_btn);
		box.exec();
		if (box.clickedButton() == update_btn) DownloadAndInstall(info);
		else if (box.clickedButton() == open_btn) QDesktopServices::openUrl(info.page_url);
		return;
	}
#endif
	const auto msg = tr("An update is available.\n\nCurrent: %1\nLatest: %2\n\nOpen the release page?").arg(current_tag, info.tag);
	if (QMessageBox::question(m_parent, tr("KytyPS5 Update"), msg, QMessageBox::Open | QMessageBox::Cancel,
	                          QMessageBox::Open) == QMessageBox::Open) {
		QDesktopServices::openUrl(info.page_url);
	}
}

void UpdateChecker::DownloadAndInstall(const UpdateInfo& info) {
#if defined(_WIN32)
	const QString app_dir     = QCoreApplication::applicationDirPath();
	const QString stage_dir   = QDir(app_dir).filePath(QStringLiteral("_UpdateStaging"));
	const QString zip_path    = QDir(stage_dir).filePath(QStringLiteral("update.zip"));
	const QString script_path = QDir(stage_dir).filePath(QStringLiteral("apply_update.ps1"));

	QDir(stage_dir).removeRecursively();
	if (!QDir().mkpath(stage_dir)) {
		QMessageBox::warning(m_parent, tr("Update Failed"), tr("Could not create staging folder:\n%1").arg(stage_dir));
		return;
	}
	auto* out_file = new QFile(zip_path, this);
	if (!out_file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		out_file->deleteLater();
		QMessageBox::warning(m_parent, tr("Update Failed"), tr("Could not write update package:\n%1").arg(zip_path));
		return;
	}
	auto* progress = new QProgressDialog(tr("Downloading %1...").arg(info.tag), tr("Cancel"), 0, 100, m_parent);
	progress->setWindowTitle(tr("Updating KytyPS5"));
	progress->setWindowModality(Qt::WindowModal);
	progress->setAutoClose(false);
	progress->setAutoReset(false);
	progress->show();

	QNetworkRequest req(info.asset_url);
	req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
	req.setRawHeader("User-Agent", "KytyPS5-zm-perf-Launcher");

	auto* reply = m_network.get(req);
	connect(progress, &QProgressDialog::canceled, reply, &QNetworkReply::abort);
	connect(reply, &QNetworkReply::downloadProgress, progress, [progress](qint64 rec, qint64 tot) {
		if (tot > 0) { progress->setMaximum(100); progress->setValue(static_cast<int>((rec * 100) / tot)); }
		else { progress->setMaximum(0); }
	});
	connect(reply, &QNetworkReply::readyRead, this, [reply, out_file]() { out_file->write(reply->readAll()); });
	connect(reply, &QNetworkReply::finished, this,
	        [this, reply, out_file, progress, app_dir, stage_dir, zip_path, script_path]() {
		        out_file->write(reply->readAll());
		        out_file->flush();
		        out_file->close();
		        const auto err     = reply->error();
		        const auto err_str = reply->errorString();
		        reply->deleteLater();
		        out_file->deleteLater();
		        progress->close();
		        progress->deleteLater();
		        if (err == QNetworkReply::OperationCanceledError) { QDir(stage_dir).removeRecursively(); return; }
		        if (err != QNetworkReply::NoError) {
			        QDir(stage_dir).removeRecursively();
			        QMessageBox::warning(m_parent, tr("Update Failed"), tr("Download failed:\n%1").arg(err_str));
			        return;
		        }
		        QFile check(zip_path);
		        if (!check.open(QIODevice::ReadOnly) || check.read(2) != QByteArray("PK")) {
			        check.close();
			        QDir(stage_dir).removeRecursively();
			        QMessageBox::warning(m_parent, tr("Update Failed"), tr("Downloaded file is not a valid ZIP archive."));
			        return;
		        }
		        check.close();

		        const qint64  pid = QCoreApplication::applicationPid();
		        const QString ps  = QStringLiteral(
		            "$ErrorActionPreference = 'Stop'\r\n"
		            "$pidToWait = %1\r\n"
		            "$appDir = '%2'\r\n"
		            "$stageDir = '%3'\r\n"
		            "$zipPath = '%4'\r\n"
		            "$extractDir = Join-Path $stageDir 'extracted'\r\n"
		            "for ($i = 0; $i -lt 60; $i++) {\r\n"
		            "  if (-not (Get-Process -Id $pidToWait -ErrorAction SilentlyContinue)) { break }\r\n"
		            "  Start-Sleep -Milliseconds 250\r\n"
		            "}\r\n"
		            "Expand-Archive -Path $zipPath -DestinationPath $extractDir -Force\r\n"
		            "Copy-Item -Path (Join-Path $extractDir '*') -Destination $appDir -Recurse -Force\r\n"
		            "Start-Process -FilePath (Join-Path $appDir 'launcher.exe') -WorkingDirectory $appDir\r\n"
		            "Start-Sleep -Seconds 1\r\n"
		            "Remove-Item -Path $stageDir -Recurse -Force -ErrorAction SilentlyContinue\r\n")
		            .arg(pid)
		            .arg(QDir::toNativeSeparators(app_dir).replace(QLatin1Char('\''), QStringLiteral("''")))
		            .arg(QDir::toNativeSeparators(stage_dir).replace(QLatin1Char('\''), QStringLiteral("''")))
		            .arg(QDir::toNativeSeparators(zip_path).replace(QLatin1Char('\''), QStringLiteral("''")));

		        QFile sf(script_path);
		        if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			        QDir(stage_dir).removeRecursively();
			        QMessageBox::warning(m_parent, tr("Update Failed"), tr("Could not write updater script."));
			        return;
		        }
		        sf.write(ps.toUtf8());
		        sf.close();

		        const QStringList args = {QStringLiteral("-NoProfile"), QStringLiteral("-ExecutionPolicy"),
		                                  QStringLiteral("Bypass"), QStringLiteral("-WindowStyle"),
		                                  QStringLiteral("Hidden"), QStringLiteral("-File"),
		                                  QDir::toNativeSeparators(script_path)};
		        if (!QProcess::startDetached(QStringLiteral("powershell.exe"), args, app_dir)) {
			        QDir(stage_dir).removeRecursively();
			        QMessageBox::warning(m_parent, tr("Update Failed"), tr("Could not start PowerShell to apply the update."));
			        return;
		        }
		        QCoreApplication::quit();
	        });
#else
	QDesktopServices::openUrl(info.page_url);
#endif
}