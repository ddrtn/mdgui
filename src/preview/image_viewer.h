#pragma once

#include <QDialog>
#include <QImage>

class ImageViewer : public QDialog {
public:
    ImageViewer(const QImage& image, const QString& description, QWidget* parent = nullptr);
};
