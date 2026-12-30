/*
 *    Copyright 2026 Thomas Curiger
 *
 *    This file is part of OpenOrienteering.
 *
 *    OpenOrienteering is free software: you can redistribute it and/or modify
 *    it under the terms of the GNU General Public License as published by
 *    the Free Software Foundation, either version 3 of the License, or
 *    (at your option) any later version.
 *
 *    OpenOrienteering is distributed in the hope that it will be useful,
 *    but WITHOUT ANY WARRANTY; without even the implied warranty of
 *    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *    GNU General Public License for more details.
 *
 *    You should have received a copy of the GNU General Public License
 *    along with OpenOrienteering.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "map_share_feature.h"

#include <Qt>
#include <QAction>
#include <QBuffer>
#include <QColor>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHostAddress>
#include <QImage>
#include <QLabel>
#include <QLatin1Char>
#include <QLatin1String>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QUrl>
#include <QVBoxLayout>

#include "core/map.h"
#include "gui/main_window.h"
#include "gui/map/map_compare_feature.h"
#include "gui/map/map_editor.h"
#include "util/qr_code.h"
#include "util/share_server.h"


namespace OpenOrienteering {

namespace {

/// The number of shared versions which are kept
constexpr int max_versions = 50;

QRegularExpression versionPattern()
{
	return QRegularExpression(QStringLiteral("_v([0-9a-f]{10})(?![0-9a-f])"));
}

QString timeText()
{
	return QDateTime::currentDateTime().toString(QStringLiteral("HH:mm"));
}

}  // namespace


MapShareFeature::MapShareFeature(MapEditorController& controller, MapCompareFeature& compare_feature)
: QObject{nullptr}
, controller{controller}
, compare_feature{compare_feature}
, server{new ShareServer(this)}
{
	show_action = new QAction(tr("Exchange with mobile devices..."), this);
	show_action->setMenuRole(QAction::NoRole);
	show_action->setStatusTip(tr("Send the map to a phone or tablet in the same network, and merge the changes."));
	connect(show_action, &QAction::triggered, this, &MapShareFeature::showDialog);
	connect(server, &ShareServer::received, this, &MapShareFeature::fileReceived);
	connect(server, &ShareServer::downloaded, this, [this](const QString& peer) {
		if (dialog)
			new QListWidgetItem(tr("%1: The map was downloaded by %2.").arg(timeText(), peer), list);
	});
}

MapShareFeature::~MapShareFeature()
{
	delete dialog;
}


// static
QString MapShareFeature::storageDirectory()
{
	return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath(QStringLiteral("shared-maps"));
}


// static
QString MapShareFeature::storeVersion(const QString& directory, const QString& map_name, const QByteArray& data)
{
	QDir dir(directory);
	if (!dir.mkpath(QStringLiteral(".")))
		return {};
	
	// The same version always gets the same name.
	auto base_name = ShareServer::safeFileName(map_name).left(80);
	base_name.remove(versionPattern());
	if (base_name.endsWith(QLatin1String(".omap")))
		base_name.chop(5);  // The default for maps without name
	auto const id = QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex().left(10));
	auto const path = dir.filePath(base_name + QLatin1String("_v") + id + QLatin1String(".omap"));
	QSaveFile file(path);
	if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
		return {};
	
	auto const versions = dir.entryInfoList({ QStringLiteral("*_v*.omap") }, QDir::Files, QDir::Time);
	auto count = 0;
	for (auto const& info : versions)
	{
		if (versionPattern().match(info.fileName()).hasMatch() && ++count > max_versions)
			QFile::remove(info.filePath());
	}
	return path;
}


// static
QString MapShareFeature::findVersion(const QString& directory, const QString& file_name)
{
	auto const match = versionPattern().match(file_name);
	if (!match.hasMatch())
		return {};
	QDir const dir(directory);
	auto const files = dir.entryList({ QLatin1String("*_v") + match.captured(1) + QLatin1String(".omap") }, QDir::Files);
	return files.isEmpty() ? QString{} : dir.filePath(files.front());
}


// static
QString MapShareFeature::storeReceived(const QString& directory, const QString& file_name, const QByteArray& data)
{
	QDir const dir(QDir(directory).filePath(QStringLiteral("received")));
	if (!dir.mkpath(QStringLiteral(".")))
		return {};
	auto const prefix = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
	auto const name = ShareServer::safeFileName(file_name);
	auto path = dir.filePath(prefix + QLatin1Char('_') + name);
	for (int i = 2; QFileInfo::exists(path); ++i)
		path = dir.filePath(prefix + QLatin1Char('-') + QString::number(i) + QLatin1Char('_') + name);
	QSaveFile file(path);
	if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
		return {};
	return path;
}


// static
QPixmap MapShareFeature::qrCode(const QByteArray& text, int module_size)
{
	QrCode const code(text);
	if (!code.isValid())
		return {};
	constexpr auto margin = 4;
	auto const size = code.size() + 2 * margin;
	QImage image(size, size, QImage::Format_RGB32);
	image.fill(Qt::white);
	for (int y = 0; y < code.size(); ++y)
	{
		for (int x = 0; x < code.size(); ++x)
		{
			if (code.isDark(x, y))
				image.setPixelColor(x + margin, y + margin, Qt::black);
		}
	}
	return QPixmap::fromImage(image.scaled(size * module_size, size * module_size));
}


void MapShareFeature::showDialog()
{
	auto* window = controller.getWindow();
	auto const addresses = ShareServer::localAddresses();
	if (addresses.isEmpty())
	{
		QMessageBox::warning(window, tr("Error"), tr("This computer is not connected to a local network."));
		return;
	}
	
	QByteArray data;
	QBuffer buffer(&data);
	buffer.open(QIODevice::WriteOnly);
	auto const path = controller.getMap()->exportToIODevice(buffer)
	                  ? storeVersion(storageDirectory(), QFileInfo(window->currentPath()).completeBaseName(), data)
	                  : QString{};
	if (path.isEmpty())
	{
		QMessageBox::warning(window, tr("Error"), tr("Cannot save file\n%1").arg(storageDirectory()));
		return;
	}
	server->setFile(QFileInfo(path).fileName(), data);
	
	if (!dialog)
	{
		dialog = new QDialog(window);
		dialog->setWindowTitle(tr("Exchange with mobile devices"));
		
		auto* explanation = new QLabel(tr("Scan the code with a phone or tablet which is connected to the same network. "
		                                  "After the work in the field, open this window again and send back the changed map."));
		explanation->setWordWrap(true);
		code_label = new QLabel();
		code_label->setAlignment(Qt::AlignCenter);
		url_label = new QLabel();
		url_label->setWordWrap(true);
		url_label->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
		address_box = new QComboBox();
		list = new QListWidget();
		auto* notes = new QLabel(tr("The map can be exchanged as long as this window is open. The transfer is not encrypted, so use a network you trust. "
		                            "If the page doesn't open, allow the connection in the firewall. Templates are not transferred."));
		notes->setWordWrap(true);
		
		auto* button_box = new QDialogButtonBox(QDialogButtonBox::Close);
		merge_button = button_box->addButton(tr("Merge changes..."), QDialogButtonBox::ActionRole);
		
		auto* form = new QFormLayout();
		form->addRow(tr("Network address:"), address_box);
		auto* layout = new QVBoxLayout(dialog);
		layout->addWidget(explanation);
		layout->addWidget(code_label);
		layout->addWidget(url_label);
		layout->addLayout(form);
		layout->addWidget(list, 1);
		layout->addWidget(notes);
		layout->addWidget(button_box);
		dialog->resize(440, 640);
		
		connect(address_box, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MapShareFeature::startServer);
		connect(merge_button, &QPushButton::clicked, this, &MapShareFeature::merge);
		connect(list, &QListWidget::itemDoubleClicked, this, &MapShareFeature::merge);
		connect(list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* item) {
			merge_button->setEnabled(item && item->data(Qt::UserRole).isValid());
		});
		connect(button_box, &QDialogButtonBox::rejected, &*dialog, &QDialog::reject);
		connect(&*dialog, &QDialog::finished, server, &ShareServer::close);
	}
	
	{
		QSignalBlocker block(address_box);
		auto const previous = address_box->currentText();
		address_box->clear();
		for (auto const& address : addresses)
			address_box->addItem(address.toString());
		address_box->setCurrentIndex(qMax(0, address_box->findText(previous)));
	}
	merge_button->setEnabled(list->currentItem() && list->currentItem()->data(Qt::UserRole).isValid());
	// The address remains valid when the action is triggered again.
	if (!dialog->isVisible())
		startServer();
	dialog->show();
	dialog->raise();
	dialog->activateWindow();
}


void MapShareFeature::startServer()
{
	if (!server->listen(QHostAddress(address_box->currentText())))
	{
		code_label->clear();
		url_label->setText(tr("Cannot start the server: %1").arg(server->errorString()));
		return;
	}
	auto const url = server->url().toString();
	code_label->setPixmap(qrCode(url.toLatin1(), 5));
	url_label->setText(url);
}


void MapShareFeature::fileReceived(const QString& file_name, const QByteArray& data)
{
	auto const path = storeReceived(storageDirectory(), file_name, data);
	if (!dialog)
		return;
	if (path.isEmpty())
	{
		new QListWidgetItem(tr("%1: Cannot save the received file %2.").arg(timeText(), file_name), list);
		return;
	}
	auto* item = new QListWidgetItem(tr("%1: Received %2").arg(timeText(), file_name), list);
	item->setData(Qt::UserRole, path);
	item->setToolTip(QDir::toNativeSeparators(path));
	list->setCurrentItem(item);
}


void MapShareFeature::merge()
{
	auto const* item = list->currentItem();
	if (!item || !item->data(Qt::UserRole).isValid())
		return;
	auto const path = item->data(Qt::UserRole).toString();
	// If there is no original version, the user will be asked.
	compare_feature.mergeFile(findVersion(storageDirectory(), QFileInfo(path).fileName()), path);
}


}  // namespace OpenOrienteering
