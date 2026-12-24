// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QDialog>
#include <QList>

#include "modplatform/ModpackExportTask.h"

// Shows which files of a modpack were found on the platform, before the
// modpack is written
class ModpackExportReviewDialog : public QDialog
{
    Q_OBJECT

public:
    ModpackExportReviewDialog(const QString& platform,
                              const QList<ModpackExport::ReviewEntry>& entries,
                              QWidget* parent = nullptr);
};
