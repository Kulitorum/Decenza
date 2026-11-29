package io.github.kulitorum.decenza_de1;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.IBinder;
import android.os.PowerManager;
import android.util.Log;

import androidx.core.app.NotificationCompat;
import androidx.core.app.ServiceCompat;

/**
 * Foreground service that keeps the app alive while connected to the DE1 via BLE.
 * Samsung and other aggressive OEMs kill background apps even with active BLE connections.
 * A foreground service with a persistent notification tells the OS this process is doing
 * user-visible work and should not be killed.
 *
 * Lifecycle is driven by BLE connection state in bletransport.cpp:
 * - Started when BLE service discovery completes (DE1 connected)
 * - Stopped when BLE disconnects (user-initiated or connection lost)
 *
 * A stop that arrives before onStartCommand has called startForeground() is
 * deferred to onStartCommand: stopping a service still owed a startForeground()
 * makes the system kill the app with ForegroundServiceDidNotStartInTimeException
 * (#2269, #1786 — BLE recovery tore the link down 0.4 s after start).
 */
public class BleConnectionService extends Service {
    private static final String TAG = "BleConnectionService";
    private static final String CHANNEL_ID = "ble_connection";
    private static final int NOTIFICATION_ID = 1;
    private PowerManager.WakeLock m_wakeLock;

    // start()/stop() run on the Qt thread, onStartCommand on the main thread.
    private static final Object s_lock = new Object();
    private static int s_pendingStarts = 0;     // startForegroundService() calls not yet in onStartCommand
    private static boolean s_stopRequested = false;

    @Override
    public void onCreate() {
        super.onCreate();
        createNotificationChannel();
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        Notification notification = buildNotification();

        int foregroundServiceType = 0;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            // API 34+: must specify foreground service type
            foregroundServiceType = ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE;
        }

        ServiceCompat.startForeground(this, NOTIFICATION_ID, notification, foregroundServiceType);

        synchronized (s_lock) {
            if (s_pendingStarts > 0) s_pendingStarts--;
            if (s_pendingStarts == 0 && s_stopRequested) {
                s_stopRequested = false;
                DiagnosticLog.d("Bluetooth", TAG, "Running stop that arrived before startForeground");
                // By startId: a no-op if a newer start was issued meanwhile,
                // which would otherwise be stopped before its own startForeground.
                stopSelf(startId);
                return START_NOT_STICKY;
            }
        }

        // Acquire a partial wake lock to keep the CPU alive while the screen is off.
        // This complements the android.app.background_running=true manifest flag:
        //   - background_running keeps the Qt event loop alive when the activity is
        //     backgrounded (screen on, another app in front).
        //   - This wake lock keeps the CPU from suspending when the display turns
        //     off entirely. Without it, Android suspends the Qt event loop,
        //     freezing all QTimers — including BatteryManager's 60-second USB
        //     charger keepalive.
        // Both are required for the DE1's 10-minute USB port reset timeout: if the
        // tablet misses the keepalive, the DE1 re-enables/resets its USB port, and
        // on battery-free tablets (Teclast P85Pro etc.) this causes an instant
        // power cut and the tablet dies. The wake lock ensures BatteryManager
        // keeps sending "charger ON" every 60s, matching de1app's behavior where
        // Tcl timers never pause.
        //
        // The wake lock is held only while the DE1 is connected (service lifecycle),
        // so it has zero impact when the machine is off or disconnected.
        if (m_wakeLock == null) {
            try {
                PowerManager pm = (PowerManager) getSystemService(Context.POWER_SERVICE);
                if (pm != null) {
                    m_wakeLock = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK,
                        "Decenza::BLEKeepalive");
                    m_wakeLock.acquire();
                    DiagnosticLog.d("Bluetooth", TAG, "Acquired PARTIAL_WAKE_LOCK for BLE keepalive");
                }
            } catch (Exception e) {
                DiagnosticLog.w("Bluetooth", TAG, "Failed to acquire wake lock: " + e.getMessage());
            }
        }

        DiagnosticLog.d("Bluetooth", TAG, "Foreground service started");

        // Don't restart if killed — C++ will restart on BLE reconnect
        return START_NOT_STICKY;
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    @Override
    public void onDestroy() {
        if (m_wakeLock != null && m_wakeLock.isHeld()) {
            m_wakeLock.release();
            DiagnosticLog.d("Bluetooth", TAG, "Released PARTIAL_WAKE_LOCK");
        }
        DiagnosticLog.d("Bluetooth", TAG, "Foreground service stopped");
        super.onDestroy();
    }

    private void createNotificationChannel() {
        NotificationChannel channel = new NotificationChannel(
            CHANNEL_ID,
            "BLE Connection",
            NotificationManager.IMPORTANCE_LOW  // Silent — no sound or vibration
        );
        channel.setDescription("Shows while connected to the DE1 espresso machine");

        NotificationManager manager = getSystemService(NotificationManager.class);
        if (manager != null) {
            manager.createNotificationChannel(channel);
        }
    }

    private Notification buildNotification() {
        NotificationCompat.Builder builder = new NotificationCompat.Builder(this, CHANNEL_ID)
            .setContentTitle("Connected to DE1")
            .setContentText("Maintaining BLE connection")
            .setSmallIcon(android.R.drawable.stat_sys_data_bluetooth)
            .setOngoing(true);

        // Tap notification to open the app
        Intent launchIntent = getPackageManager().getLaunchIntentForPackage(getPackageName());
        if (launchIntent != null) {
            PendingIntent pendingIntent = PendingIntent.getActivity(
                this, 0, launchIntent,
                PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE
            );
            builder.setContentIntent(pendingIntent);
        }

        return builder.build();
    }

    // Called from C++ via JNI
    public static void start(Context context) {
        DiagnosticLog.d("Bluetooth", TAG, "Starting BLE connection service");
        Intent intent = new Intent(context, BleConnectionService.class);
        synchronized (s_lock) {
            s_stopRequested = false;
            s_pendingStarts++;
            try {
                context.startForegroundService(intent);
            } catch (Exception e) {
                s_pendingStarts--;
                // Android 12+ throws ForegroundServiceStartNotAllowedException
                // if app is not in a foreground state. Safe to ignore — the service
                // is a keep-alive optimization, not a functional requirement.
                DiagnosticLog.w("Bluetooth", TAG, "Could not start foreground service: " + e.getMessage());
            }
        }
    }

    // Called from C++ via JNI
    public static void stop(Context context) {
        synchronized (s_lock) {
            if (s_pendingStarts > 0) {
                s_stopRequested = true;
                DiagnosticLog.d("Bluetooth", TAG, "Stop deferred until the pending start calls startForeground");
                return;
            }
            DiagnosticLog.d("Bluetooth", TAG, "Stopping BLE connection service");
            Intent intent = new Intent(context, BleConnectionService.class);
            context.stopService(intent);
        }
    }
}
