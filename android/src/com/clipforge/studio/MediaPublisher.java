package com.clipforge.studio;

import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Context;
import android.media.MediaScannerConnection;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.provider.MediaStore;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * Puts a finished export where the phone can find it.
 *
 * <p>The export is written inside the application's own folder, which no file
 * manager shows. This class copies the finished file into shared storage: through
 * MediaStore under Movies/ClipForge from Android 10, where no permission is
 * needed, and into the same folder directly on older versions, where it is.
 *
 * <p>It is called from the export thread, never the interface thread, because it
 * copies the whole file.
 */
public final class MediaPublisher {
    private static final String FOLDER = "ClipForge";

    private MediaPublisher() {
    }

    /**
     * Copies the file into shared storage.
     *
     * @return the location a person can look for, such as "Movies/ClipForge/x.mp4",
     *         or an empty string when the copy did not happen.
     */
    public static String publish(Context context, String sourcePath, String displayName) {
        File source = new File(sourcePath);
        if (!source.isFile() || source.length() == 0) {
            return "";
        }
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                return publishWithMediaStore(context, source, displayName);
            }
            return publishToPublicFolder(context, source, displayName);
        } catch (Exception e) {
            return "";
        }
    }

    /**
     * Copies a finished text file - subtitles, a project copy - into Documents/ClipForge,
     * where the phone's file manager shows it.
     *
     * @return the location a person can look for, or an empty string on failure.
     */
    public static String publishDocument(Context context, String sourcePath, String displayName,
                                         String mimeType) {
        File source = new File(sourcePath);
        if (!source.isFile() || source.length() == 0) {
            return "";
        }
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                ContentResolver resolver = context.getContentResolver();
                ContentValues values = new ContentValues();
                values.put(MediaStore.Downloads.DISPLAY_NAME, displayName);
                values.put(MediaStore.Downloads.MIME_TYPE, mimeType);
                values.put(MediaStore.Downloads.RELATIVE_PATH,
                        Environment.DIRECTORY_DOCUMENTS + "/" + FOLDER);
                values.put(MediaStore.Downloads.IS_PENDING, 1);
                Uri item = resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values);
                if (item == null) {
                    return "";
                }
                try (InputStream in = new FileInputStream(source);
                     OutputStream out = resolver.openOutputStream(item)) {
                    if (out == null) {
                        resolver.delete(item, null, null);
                        return "";
                    }
                    copy(in, out);
                } catch (Exception e) {
                    resolver.delete(item, null, null);
                    return "";
                }
                ContentValues done = new ContentValues();
                done.put(MediaStore.Downloads.IS_PENDING, 0);
                resolver.update(item, done, null, null);
                return Environment.DIRECTORY_DOCUMENTS + "/" + FOLDER + "/" + displayName;
            }
            return publishDocumentToPublicFolder(source, displayName);
        } catch (Exception e) {
            return "";
        }
    }

    @SuppressWarnings("deprecation")
    private static String publishDocumentToPublicFolder(File source, String displayName)
            throws Exception {
        File folder = new File(
                Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOCUMENTS), FOLDER);
        if (!folder.isDirectory() && !folder.mkdirs()) {
            return "";
        }
        File target = new File(folder, displayName);
        try (InputStream in = new FileInputStream(source);
             OutputStream out = new FileOutputStream(target)) {
            copy(in, out);
        }
        return Environment.DIRECTORY_DOCUMENTS + "/" + FOLDER + "/" + displayName;
    }

    /**
     * Copies a file the user picked in the system dialog - which arrives as a
     * content:// URI, not a path - into the app's own folder so it can be read.
     *
     * @return the local path, or an empty string on failure.
     */
    public static String copyPickedFile(Context context, String uriString, String destinationPath) {
        try {
            ContentResolver resolver = context.getContentResolver();
            try (InputStream in = resolver.openInputStream(Uri.parse(uriString));
                 OutputStream out = new FileOutputStream(destinationPath)) {
                if (in == null) {
                    return "";
                }
                copy(in, out);
            }
            return destinationPath;
        } catch (Exception e) {
            return "";
        }
    }

    private static String publishWithMediaStore(Context context, File source, String displayName)
            throws Exception {
        ContentResolver resolver = context.getContentResolver();
        ContentValues values = new ContentValues();
        values.put(MediaStore.Video.Media.DISPLAY_NAME, displayName);
        values.put(MediaStore.Video.Media.MIME_TYPE, "video/mp4");
        values.put(MediaStore.Video.Media.RELATIVE_PATH, Environment.DIRECTORY_MOVIES + "/" + FOLDER);
        // Pending until the bytes are all there, so nothing indexes half a file.
        values.put(MediaStore.Video.Media.IS_PENDING, 1);
        Uri item = resolver.insert(MediaStore.Video.Media.EXTERNAL_CONTENT_URI, values);
        if (item == null) {
            return "";
        }
        try (InputStream in = new FileInputStream(source);
             OutputStream out = resolver.openOutputStream(item)) {
            if (out == null) {
                resolver.delete(item, null, null);
                return "";
            }
            copy(in, out);
        } catch (Exception e) {
            resolver.delete(item, null, null);
            return "";
        }
        ContentValues done = new ContentValues();
        done.put(MediaStore.Video.Media.IS_PENDING, 0);
        resolver.update(item, done, null, null);
        return Environment.DIRECTORY_MOVIES + "/" + FOLDER + "/" + displayName;
    }

    @SuppressWarnings("deprecation")
    private static String publishToPublicFolder(Context context, File source, String displayName)
            throws Exception {
        File folder = new File(
                Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_MOVIES), FOLDER);
        if (!folder.isDirectory() && !folder.mkdirs()) {
            return "";
        }
        File target = new File(folder, displayName);
        try (InputStream in = new FileInputStream(source);
             OutputStream out = new FileOutputStream(target)) {
            copy(in, out);
        }
        // Without the scan the file exists and the gallery never lists it.
        MediaScannerConnection.scanFile(context, new String[]{target.getAbsolutePath()},
                new String[]{"video/mp4"}, null);
        return Environment.DIRECTORY_MOVIES + "/" + FOLDER + "/" + displayName;
    }

    private static void copy(InputStream in, OutputStream out) throws Exception {
        byte[] buffer = new byte[64 * 1024];
        int read;
        while ((read = in.read(buffer)) > 0) {
            out.write(buffer, 0, read);
        }
        out.flush();
    }
}
