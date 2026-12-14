#pragma once

// Compiles to nothing without DECENZA_SIMULATOR, like de1simulator.h, whose signals it drives:
// that is every desktop configuration plus Debug on Android and iOS. (moc then reports "No
// relevant classes found" for this header on those builds; that note is expected.)
#ifdef DECENZA_SIMULATOR

#include <QObject>
#include <QColor>
#include <QVariantList>

class DE1Device;
class DE1Simulator;

// 5 buttons and a ring of 12 RGB LEDs, like the real GHC
class GHCSimulator : public QObject {
    Q_OBJECT

    Q_PROPERTY(QVariantList ledColors READ ledColors NOTIFY ledColorsChanged)
    Q_PROPERTY(bool stopPressed READ stopPressed NOTIFY stopPressedChanged)
    Q_PROPERTY(ActiveFunction activeFunction READ activeFunction NOTIFY activeFunctionChanged)

public:
    enum class ActiveFunction {
        None,
        Espresso,
        Steam,
        HotWater,
        Flush
    };
    Q_ENUM(ActiveFunction)

    explicit GHCSimulator(QObject* parent = nullptr);

    void setDE1Device(DE1Device* device);
    void setDE1Simulator(DE1Simulator* simulator);

    QVariantList ledColors() const;
    bool stopPressed() const { return m_stopPressed; }
    ActiveFunction activeFunction() const { return m_activeFunction; }

public slots:
    // Button press handlers (called from QML)
    void pressEspresso();
    void pressSteam();
    void pressHotWater();
    void pressFlush();
    void pressStop();
    void releaseStop();

    // Raising a window triggers activation; m_isRaisingWindows breaks that loop
    void mainWindowActivated();
    void ghcWindowActivated();

    void onShotSample(double pressure, double flow);

    void onStateChanged();
    void onSimulatorStateChanged();

signals:
    void ledColorsChanged();
    void stopPressedChanged();
    void activeFunctionChanged();
    void raiseMainWindow();
    void raiseGhcWindow();

private:
    void setAllLeds(const QColor& color);
    void setLedRange(int start, int count, const QColor& color);
    void updateEspressoLeds(double pressure, double flow);

    // LED i sits at i o'clock (0 = 12:00).
    //
    // Button LED groups (3 LEDs closest to each button):
    // HotWater (top): 11, 0, 1
    // Steam (right): 2, 3, 4
    // Espresso (bottom): 5, 6, 7
    // Flush (left): 8, 9, 10
    static constexpr int LED_COUNT = 12;

    QColor m_leds[LED_COUNT];
    DE1Device* m_device = nullptr;
    DE1Simulator* m_simulator = nullptr;
    bool m_stopPressed = false;
    ActiveFunction m_activeFunction = ActiveFunction::None;
    bool m_isRaisingWindows = false;

    // Pressure/flow scaling
    static constexpr double MAX_PRESSURE = 12.0;  // bar
    static constexpr double MAX_FLOW = 6.0;       // ml/s
};

#endif  // DECENZA_SIMULATOR
