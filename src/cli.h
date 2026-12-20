#pragma once

#include <QString>
#include <QStringList>

// Commands that run without a window: notes, search, help and skill install.
bool isCliCommand(const QString &word);
QString cliSummary();
int runCli(const QStringList &arguments);
