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

#ifndef OPENORIENTEERING_FILE_BACKUP_H
#define OPENORIENTEERING_FILE_BACKUP_H

class QString;

namespace OpenOrienteering {


/**
 * Returns the path of the backup copy for the given file.
 */
QString backupPath(const QString& path);


/**
 * Creates a backup copy of the given file, replacing a previous backup copy.
 * 
 * The previous backup copy is kept until the new one is complete.
 * Returns false if the backup copy could not be created.
 */
bool createBackup(const QString& path);


}  // namespace OpenOrienteering

#endif // OPENORIENTEERING_FILE_BACKUP_H
