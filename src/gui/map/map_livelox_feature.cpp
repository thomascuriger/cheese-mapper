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

#include "map_livelox_feature.h"

#include <vector>

#include <Qt>
#include <QAction>
#include <QComboBox>
#include <QDateTime>
#include <QDateTimeEdit>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLatin1Char>
#include <QLatin1String>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QSaveFile>
#include <QSettings>
#include <QStringList>
#include <QTime>
#include <QUrl>
#include <QVariant>
#include <QVBoxLayout>

#include "core/map.h"
#include "fileformats/livelox_client.h"
#include "gui/main_window.h"
#include "gui/map/map_editor.h"


namespace OpenOrienteering {

namespace {

constexpr quint16 redirect_port = 52700;

std::vector<LiveloxFile> allFiles(const LiveloxPackage& package)
{
	auto files = package.files;
	files.push_back({ QStringLiteral("map.pgw"), package.world_file });
	return files;
}

}  // namespace


MapLiveloxFeature::MapLiveloxFeature(MapEditorController& controller)
: QObject{nullptr}
, controller{controller}
, client{new LiveloxClient(this)}
{
	show_action = new QAction(tr("Send to Livelox..."), this);
	show_action->setMenuRole(QAction::NoRole);
	show_action->setStatusTip(tr("Create an event at Livelox from the map and the courses."));
	connect(show_action, &QAction::triggered, this, &MapLiveloxFeature::showDialog);
	
	auto const open_page = [](const QUrl& url) {
		// The address comes from the network.
		if (url.scheme() == QLatin1String("https"))
			QDesktopServices::openUrl(url);
	};
	connect(client, &LiveloxClient::loginRequired, this, open_page);
	connect(client, &LiveloxClient::progress, this, [this](const QString& text) {
		if (dialog)
			status_label->setText(text);
	});
	connect(client, &LiveloxClient::finished, this, [this, open_page](const QUrl& url) {
		open_page(url);
		if (!dialog)
			return;
		setActive(false);
		status_label->setText(tr("The data was uploaded. Complete the event in the web browser."));
	});
	connect(client, &LiveloxClient::failed, this, [this](const QString& error) {
		if (!dialog)
			return;
		setActive(false);
		status_label->setText(tr("The upload failed."));
		QMessageBox::warning(dialog, tr("Error"), error);
	});
}

MapLiveloxFeature::~MapLiveloxFeature()
{
	delete dialog;
}


void MapLiveloxFeature::showDialog()
{
	if (!dialog)
	{
		dialog = new QDialog(controller.getWindow());
		dialog->setWindowTitle(tr("Send to Livelox"));
		QSettings settings;
		settings.beginGroup(QStringLiteral("Livelox"));
		
		name_edit = new QLineEdit(QFileInfo(controller.getWindow()->currentPath()).completeBaseName());
		auto const start = QDateTime(QDateTime::currentDateTime().date().addDays(1), QTime(10, 0));
		start_edit = new QDateTimeEdit(start);
		start_edit->setCalendarPopup(true);
		end_edit = new QDateTimeEdit(start.addSecs(4 * 3600));
		end_edit->setCalendarPopup(true);
		organiser_edit = new QLineEdit(settings.value(QStringLiteral("organiser")).toString());
		country_edit = new QLineEdit(settings.value(QStringLiteral("country")).toString());
		country_edit->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[A-Za-z]{3}")), country_edit));
		country_edit->setPlaceholderText(tr("Three letters, e.g. CHE"));
		level_box = new QComboBox();
		level_box->addItem(tr("Club training"), QStringLiteral("club"));
		level_box->addItem(tr("Local training"), QStringLiteral("local"));
		level_box->addItem(tr("Regional competition"), QStringLiteral("regional"));
		level_box->addItem(tr("National competition"), QStringLiteral("national"));
		level_box->addItem(tr("International competition"), QStringLiteral("international"));
		level_box->setCurrentIndex(qMax(0, level_box->findData(settings.value(QStringLiteral("level")))));
		type_box = new QComboBox();
		type_box->addItems({ tr("Individual"), tr("Relay") });
		client_edit = new QLineEdit(settings.value(QStringLiteral("clientId")).toString());
		client_edit->setPlaceholderText(tr("Assigned by Livelox"));
		
		auto* notes = new QLabel(tr("The direct upload needs a client ID. Livelox (info@livelox.com) assigns it on request, for the redirect address %1. "
		                            "Without client ID, save the files, and select them when creating the event on the Livelox website.")
		                         .arg(LiveloxClient::redirectUri(redirect_port)));
		notes->setWordWrap(true);
		notes->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
		status_label = new QLabel();
		status_label->setWordWrap(true);
		
		auto* button_box = new QDialogButtonBox(QDialogButtonBox::Close);
		auto* save_button = button_box->addButton(tr("Save files..."), QDialogButtonBox::ActionRole);
		upload_button = button_box->addButton(tr("Upload"), QDialogButtonBox::ActionRole);
		
		auto* form = new QFormLayout();
		form->addRow(tr("Event:"), name_edit);
		form->addRow(tr("Start:"), start_edit);
		form->addRow(tr("End:"), end_edit);
		form->addRow(tr("Level:"), level_box);
		form->addRow(tr("Type:"), type_box);
		form->addRow(tr("Organiser:"), organiser_edit);
		form->addRow(tr("Country code:"), country_edit);
		form->addRow(tr("Client ID:"), client_edit);
		auto* layout = new QVBoxLayout(dialog);
		layout->addLayout(form);
		layout->addWidget(notes);
		layout->addWidget(status_label);
		layout->addStretch(1);
		layout->addWidget(button_box);
		dialog->resize(460, dialog->sizeHint().height());
		
		connect(start_edit, &QDateTimeEdit::dateTimeChanged, end_edit, [this](const QDateTime& time) {
			if (end_edit->dateTime() <= time)
				end_edit->setDateTime(time.addSecs(4 * 3600));
		});
		connect(client_edit, &QLineEdit::textChanged, this, [this]() { setActive(client->isActive()); });
		connect(save_button, &QPushButton::clicked, this, &MapLiveloxFeature::saveFilesClicked);
		connect(upload_button, &QPushButton::clicked, this, &MapLiveloxFeature::uploadClicked);
		connect(button_box, &QDialogButtonBox::rejected, &*dialog, &QDialog::reject);
		connect(&*dialog, &QDialog::finished, this, [this]() {
			client->cancel();
			setActive(false);
			status_label->clear();
		});
	}
	setActive(client->isActive());
	dialog->show();
	dialog->raise();
	dialog->activateWindow();
}


void MapLiveloxFeature::setActive(bool active)
{
	upload_button->setEnabled(!active && !client_edit->text().trimmed().isEmpty());
}


bool MapLiveloxFeature::makePackage(LiveloxPackage& package)
{
	LiveloxEvent event;
	event.name = name_edit->text();
	event.start = start_edit->dateTime();
	event.end = end_edit->dateTime();
	event.organiser = organiser_edit->text();
	event.country = country_edit->hasAcceptableInput() ? country_edit->text() : QString{};
	event.level = level_box->currentData().toString();
	event.relay = type_box->currentIndex() == 1;
	
	QSettings settings;
	settings.beginGroup(QStringLiteral("Livelox"));
	settings.setValue(QStringLiteral("organiser"), event.organiser);
	settings.setValue(QStringLiteral("country"), event.country);
	settings.setValue(QStringLiteral("level"), event.level);
	settings.setValue(QStringLiteral("clientId"), client_edit->text().trimmed());
	
	QString error;
	package = LiveloxClient::createPackage(*controller.getMap(), event, &error);
	if (!error.isEmpty())
		QMessageBox::warning(dialog, tr("Error"), error);
	return error.isEmpty();
}


// static
bool MapLiveloxFeature::saveFiles(const LiveloxPackage& package, const QString& directory, QString* error)
{
	QDir const dir(directory);
	for (auto const& file : allFiles(package))
	{
		QSaveFile output(dir.filePath(file.name));
		if (!output.open(QIODevice::WriteOnly) || output.write(file.data) != file.data.size() || !output.commit())
		{
			*error = tr("Cannot save file\n%1:\n%2").arg(output.fileName(), output.errorString());
			return false;
		}
	}
	return true;
}


void MapLiveloxFeature::saveFilesClicked()
{
	LiveloxPackage package;
	if (!makePackage(package))
		return;
	auto const directory = QFileDialog::getExistingDirectory(dialog, tr("Save files..."), QFileInfo(controller.getWindow()->currentPath()).absolutePath());
	if (directory.isEmpty())
		return;
	QStringList existing;
	for (auto const& file : allFiles(package))
	{
		if (QFileInfo::exists(QDir(directory).filePath(file.name)))
			existing.push_back(file.name);
	}
	if (!existing.isEmpty()
	    && QMessageBox::question(dialog, tr("Save files..."), tr("Replace the existing files?") + QLatin1Char('\n') + existing.join(QLatin1Char('\n'))) != QMessageBox::Yes)
		return;
	QString error;
	if (saveFiles(package, directory, &error))
		status_label->setText(tr("The files were saved in %1.").arg(QDir::toNativeSeparators(directory)));
	else
		QMessageBox::warning(dialog, tr("Error"), error);
}


void MapLiveloxFeature::uploadClicked()
{
	LiveloxPackage package;
	if (!makePackage(package))
		return;
	client->setClientId(client_edit->text().trimmed());
	client->setPort(redirect_port);
	setActive(true);
	client->upload(package);
}


}  // namespace OpenOrienteering
