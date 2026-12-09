package io.github.opendriver2.quest;

import android.content.Context;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;

final class DiscSource {
    static { System.loadLibrary("gamedisc"); }
    private DiscSource() {}

    interface Importer { int run(int fd, String root) throws IOException; }

    static File dataRoot(Context context) {
        File root = context.getFilesDir();
        if (!new File(root, "config.ini").isFile()) {
            File external = context.getExternalFilesDir(null);
            if (external != null && (new File(external, "config.ini").isFile()
                    || new File(external, "DRIVER2/LEVELS/CHICAGO.LEV").isFile())) return external;
        }

        return root;
    }

    static int importUri(Context context, Uri uri, Importer importer) throws IOException {
        File root = dataRoot(context);
        try (ParcelFileDescriptor source = context.getContentResolver().openFileDescriptor(uri, "r")) {
            if (source == null) throw new IOException("Cannot open selected disc");
            if (source.getStatSize() > 0) return importer.run(source.getFd(), root.getAbsolutePath());
            // Non-seekable document providers can return a pipe.
            File image = File.createTempFile("ps1-disc-", ".img", context.getCacheDir());
            try {
                try (InputStream input = new ParcelFileDescriptor.AutoCloseInputStream(
                            ParcelFileDescriptor.dup(source.getFileDescriptor()));
                     FileOutputStream output = new FileOutputStream(image)) {
                    byte[] buf = new byte[65536];
                    for (int n; (n = input.read(buf)) != -1;) output.write(buf, 0, n);
                }
                try (ParcelFileDescriptor cached = ParcelFileDescriptor.open(image, ParcelFileDescriptor.MODE_READ_ONLY)) {
                    return importer.run(cached.getFd(), root.getAbsolutePath());
                }
            } finally { image.delete(); }
        }
    }
}
