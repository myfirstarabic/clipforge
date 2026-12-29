package com.clipforge.studio;

import android.app.Activity;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.IBinder;
import android.os.PowerManager;

/**
 * Keeps an export running while the app is in the background.
 *
 * <p>The export itself is a thread inside the Qt application, so the only thing
 * that can kill it is Android killing or freezing the process. An application
 * with no visible activity has no such protection; a foreground service in the
 * same process does. That is all this class is: a notification, a wake lock, and
 * the promise to Android that the process is doing something the user asked for.
 *
 * <p>It does not survive the user swiping the task away. Qt ends the application
 * when its activity is destroyed, and nothing in this process outlives that.
 */
public class ExportService extends Service {
    private static final String CHANNEL_ID = "clipforge_export";
    private static final int NOTIFICATION_ID = 0x4346;   // "CF"
    private static final int PERMISSION_REQUEST = 0x4347;
    private static final String ACTION_START = "com.clipforge.studio.EXPORT_START";
    private static final String ACTION_UPDATE = "com.clipforge.studio.EXPORT_UPDATE";
    private static final String ACTION_STOP = "com.clipforge.studio.EXPORT_STOP";
    private static final String EXTRA_PERCENT = "percent";
    private static final String POST_NOTIFICATIONS = "android.permission.POST_NOTIFICATIONS";

    // Escapes rather than literal Arabic so the text is the same whatever
    // encoding javac reads this file with: جارٍ التصدير…
    private static final String RUNNING = "\u062c\u0627\u0631\u064d\u0020\u0627\u0644\u062a\u0635\u062f\u064a\u0631\u2026";

    private PowerManager.WakeLock wakeLock;

    /** Starts the service, or tells the running one how far along the export is. */
    public static void start(Context context, int percent) {
        if (Build.VERSION.SDK_INT >= 33
                && context.checkSelfPermission(POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED
                && context instanceof Activity) {
            // Without it the export still runs, but the notification is hidden
            // and the user has no sign of it. Denial is not an error here.
            ((Activity) context).requestPermissions(new String[]{POST_NOTIFICATIONS}, PERMISSION_REQUEST);
        }
        Intent intent = new Intent(context, ExportService.class);
        intent.setAction(ACTION_START).putExtra(EXTRA_PERCENT, percent);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            context.startForegroundService(intent);
        } else {
            context.startService(intent);
        }
    }

    public static void update(Context context, int percent) {
        Intent intent = new Intent(context, ExportService.class);
        intent.setAction(ACTION_UPDATE).putExtra(EXTRA_PERCENT, percent);
        context.startService(intent);
    }

    public static void stop(Context context) {
        Intent intent = new Intent(context, ExportService.class);
        intent.setAction(ACTION_STOP);
        context.startService(intent);
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    @Override
    public void onCreate() {
        super.onCreate();
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            NotificationManager manager =
                    (NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE);
            if (manager != null) {
                NotificationChannel channel = new NotificationChannel(
                        CHANNEL_ID, "Export", NotificationManager.IMPORTANCE_LOW);
                channel.setDescription("Shown while an export is running");
                channel.setShowBadge(false);
                manager.createNotificationChannel(channel);
            }
        }
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        String action = intent != null ? intent.getAction() : ACTION_START;
        if (ACTION_STOP.equals(action)) {
            releaseWakeLock();
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
                stopForeground(STOP_FOREGROUND_REMOVE);
            } else {
                stopForeground(true);
            }
            stopSelf();
            return START_NOT_STICKY;
        }
        int percent = intent != null ? intent.getIntExtra(EXTRA_PERCENT, -1) : -1;
        startAsForeground(percent);
        if (ACTION_START.equals(action)) {
            acquireWakeLock();
        }
        // Never restarted on its own: there is no export to resume, and a
        // restarted service would be a notification with nothing behind it.
        return START_NOT_STICKY;
    }

    @Override
    public void onDestroy() {
        releaseWakeLock();
        super.onDestroy();
    }

    private void startAsForeground(int percent) {
        Notification.Builder builder = Build.VERSION.SDK_INT >= Build.VERSION_CODES.O
                ? new Notification.Builder(this, CHANNEL_ID)
                : new Notification.Builder(this);
        builder.setContentTitle("ClipForge Studio")
                .setContentText(percent >= 0 ? RUNNING + " " + percent + "%" : RUNNING)
                .setSmallIcon(android.R.drawable.stat_sys_upload)
                .setOngoing(true)
                .setOnlyAlertOnce(true)
                .setShowWhen(false)
                .setProgress(100, percent >= 0 ? percent : 0, percent < 0);
        Intent open = new Intent(this, org.qtproject.qt.android.bindings.QtActivity.class);
        open.setFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP);
        builder.setContentIntent(PendingIntent.getActivity(this, 0, open,
                PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE));
        Notification notification = builder.build();
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            startForeground(NOTIFICATION_ID, notification, ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC);
        } else {
            startForeground(NOTIFICATION_ID, notification);
        }
    }

    private void acquireWakeLock() {
        if (wakeLock != null) {
            return;
        }
        PowerManager manager = (PowerManager) getSystemService(Context.POWER_SERVICE);
        if (manager == null) {
            return;
        }
        wakeLock = manager.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "ClipForge:export");
        wakeLock.setReferenceCounted(false);
        wakeLock.acquire();
    }

    private void releaseWakeLock() {
        if (wakeLock != null && wakeLock.isHeld()) {
            wakeLock.release();
        }
        wakeLock = null;
    }
}
