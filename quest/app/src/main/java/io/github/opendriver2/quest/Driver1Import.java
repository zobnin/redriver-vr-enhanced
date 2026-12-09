package io.github.opendriver2.quest;

import android.content.Context;
import android.net.Uri;
import java.io.IOException;

/** Import the selected Driver disc. Call from a worker thread. */
public final class Driver1Import {
    private Driver1Import() {}
    private static native String importDisc(int fd, String root);

    public static void fromUri(Context context, Uri uri) throws IOException {
        DiscSource.importUri(context, uri, (fd, root) -> {
            String error = importDisc(fd, root);
            if (error != null) throw new IOException(error);
            return 0;
        });
    }
}
