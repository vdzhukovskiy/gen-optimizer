#pragma once
#include <QDialog>
#include <stop_token>

class QThread;
class QLineEdit;
class QProgressBar;
class QLabel;
class QPushButton;

class PublicationDialog final : public QDialog
{
 public:
   explicit PublicationDialog(QWidget *parent = nullptr);
   ~PublicationDialog() override;
   void reject() override;

 private:
   void start();
   void setRunning(bool running);
   QWidget *fields_;
   QLineEdit *input_, *layer_, *key_, *profile_, *directory_;
   QProgressBar *progress_;
   QLabel *status_;
   QPushButton *run_, *cancel_;
   QThread *worker_ = nullptr;
   std::stop_source stop_;
};
