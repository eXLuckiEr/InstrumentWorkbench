#pragma once
#include <QByteArray>
#include <QElapsedTimer>
#include <QPointF>
#include <QString>
#include <QVariantList>
#include <QVector>
#include <QWidget>

class QToolButton;

// The package of a device drawn from its BSDL: a grid of balls (BGA: A1, T10, AB22...) or a frame of pins (QFP/QFN:
// 1..N). Every ball is a circle with the level of the pin: 0 blue, 1 green, unknown gray, driven by the device with an
// orange ring, changed a moment ago with a yellow one. Balls that cannot be read (power, ground, configuration) are
// drawn pale. The place of a ball comes from its name only, so the picture follows any BSDL file.
class BallMapWidget : public QWidget
{
    Q_OBJECT
public:
    explicit BallMapWidget(QWidget *parent = nullptr);

    void setBalls(const QVariantList &balls);   // the model key "balls"
    void setValues(const QByteArray &values);   // the model key "values"
    void setDevice(int dev);
    void refreshRecent();                       // the yellow ring fades with time
    void resetChanges();

signals:
    void ballClicked(const QString &ball, int dev);

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *) override;
    QSize sizeHint() const override { return {640, 480}; }

private:
    struct Ball {
        int dev = 0;
        QString name;
        QString port;
        QString net;
        int index = -1;
        int pin = -1;      // number in the list of the pins that are read, -1: not readable
        int row = 0;
        int col = 0;
    };
    struct Metrics {
        double cell = 0, x0 = 0, y0 = 0;
    };

    void showLegend();
    void layoutBalls();
    Metrics metrics() const;
    QPointF centre(const Ball &b, const Metrics &m) const;
    int ballAt(const QPointF &p) const;
    QString describe(const Ball &b) const;

    QVector<Ball> m_all;
    QVector<Ball> m_shown;    // the balls of the chosen device with their places
    int m_device = -1;
    int m_rows = 0, m_cols = 0;
    bool m_frame = false;     // pins around a square instead of a grid
    QVector<uint8_t> m_values;
    QVector<qint64> m_changedAt;
    QElapsedTimer m_clock;
    bool m_haveValues = false;
    int m_hover = -1;
    QToolButton *m_help = nullptr;   // "?" in the corner: what the colors mean
};
