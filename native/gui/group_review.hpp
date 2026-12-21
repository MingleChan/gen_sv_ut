#pragma once

class QWidget;
class QString;

namespace svut::desktop {
// Review only: no command, callback, or UI control can write the proposed copy.
void showGroupingReview(QWidget* owner, const QString& root);
}
