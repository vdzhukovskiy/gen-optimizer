#include "publication_dialog.h"

#include "publication.h"

#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QThread>
#include <QVBoxLayout>
#include <memory>

PublicationDialog::PublicationDialog(QWidget *parent) : QDialog(parent)
{
   setWindowTitle(tr("Publish administrative boundaries"));
   resize(560, 320);
   auto *layout = new QVBoxLayout(this);
   fields_ = new QWidget(this);
   auto *form = new QFormLayout(fields_);
   auto add = [&](QString label, QString name, QString filter = {})
   {
      auto *edit = new QLineEdit(fields_);
      edit->setObjectName(name);
      auto *row = new QHBoxLayout;
      row->addWidget(edit);
      if (!filter.isEmpty())
      {
         auto *browse = new QPushButton(tr("Browse…"), fields_);
         row->addWidget(browse);
         connect(browse, &QPushButton::clicked, this,
                 [this, filter, edit, label]
                 {
                    const auto file =
                       QFileDialog::getOpenFileName(this, label, edit->text(), filter);
                    if (!file.isEmpty())
                       edit->setText(file);
                 });
      }
      form->addRow(label, row);
      return edit;
   };
   input_ = add(tr("Input GeoPackage"), "input", tr("GeoPackage (*.gpkg)"));
   layer_ = add(tr("Layer name"), "layer");
   key_ = add(tr("Stable ID field"), "key");
   profile_ = add(tr("Processing profile"), "profile", tr("JSON (*.json)"));
   directory_ = add(tr("New output directory"), "directory");
   directory_->setPlaceholderText(tr("Enter a new path under an existing directory"));
   layout->addWidget(fields_);
   progress_ = new QProgressBar(this);
   layout->addWidget(progress_);
   status_ = new QLabel(tr("Uses the file on disk. The current map will stay unchanged."), this);
   status_->setWordWrap(true);
   status_->setTextFormat(Qt::PlainText);
   layout->addWidget(status_);
   auto *buttons = new QHBoxLayout;
   run_ = new QPushButton(tr("Publish"), this);
   run_->setObjectName("publish");
   cancel_ = new QPushButton(tr("Close"), this);
   buttons->addWidget(run_);
   buttons->addWidget(cancel_);
   layout->addLayout(buttons);
   connect(run_, &QPushButton::clicked, this, &PublicationDialog::start);
   connect(cancel_, &QPushButton::clicked, this, &PublicationDialog::reject);
}

PublicationDialog::~PublicationDialog()
{
   stop_.request_stop();
   if (worker_)
      worker_->wait();
}

void PublicationDialog::reject()
{
   if (worker_)
   {
      stop_.request_stop();
      status_->setText(tr("Cancelling…"));
      return;
   }
   QDialog::reject();
}

void PublicationDialog::setRunning(bool running)
{
   run_->setEnabled(!running);
   fields_->setEnabled(!running);
   cancel_->setText(running ? tr("Cancel") : tr("Close"));
}

void PublicationDialog::start()
{
   if (worker_)
      return;
   coverage::Request request{
      input_->text(), layer_->text(), key_->text(), profile_->text(), directory_->text(), {}, {}};
   stop_ = std::stop_source();
   auto result = std::make_shared<coverage::Result>();
   auto progress = [this](int value, int count)
   {
      QMetaObject::invokeMethod(
         this,
         [this, value, count]
         {
            progress_->setRange(0, count);
            progress_->setValue(value);
         },
         Qt::QueuedConnection);
   };
   worker_ = QThread::create([request, token = stop_.get_token(), result, progress]
                             { *result = coverage::run(request, token, progress); });
   worker_->setParent(this);
   connect(worker_, &QThread::finished, this,
           [this, result]
           {
              worker_->deleteLater();
              worker_ = nullptr;
              setRunning(false);
              if (progress_->maximum() == 0)
                 progress_->setRange(0, 1);
              status_->setText(result->message);
           });
   status_->setText(tr("Validating, searching and checking the output…"));
   progress_->setRange(0, 0);
   setRunning(true);
   worker_->start();
}
