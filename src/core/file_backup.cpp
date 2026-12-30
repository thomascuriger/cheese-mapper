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

#include "file_backup.h"

#include <QFile>
#include <QIODevice>
#include <QLatin1String>
#include <QSaveFile>
#include <QString>


namespace OpenOrienteering {


QString backupPath(const QString& path)
{
	return path + QLatin1String(".bak");
}


bool createBackup(const QString& path)
{
	QFile source(path);
	if (!source.open(QIODevice::ReadOnly))
		return false;
	
	QSaveFile target(backupPath(path));
	if (!target.open(QIODevice::WriteOnly))
		return false;
	
	while (!source.atEnd())
	{
		auto const data = source.read(1 << 20);
		if (data.isEmpty() || target.write(data) != data.size())
			return false;
	}
	return source.error() == QFile::NoError && target.commit();
}


}  // namespace OpenOrienteering
