package io.github.opendriver2.quest;

import android.content.Context;
import android.net.Uri;
import java.io.IOException;

public final class Driver2Import {
    public static final int DISC_1 = 1;
    public static final int DISC_2 = 2;
    private Driver2Import() {}
    private static native int importDisc(int fd, String root) throws IOException;

    /** Import one selected image on a worker thread before starting the game.
     * Returns DISC_1 or DISC_2. */
    public static int fromUri(Context context, Uri uri) throws IOException {
        return DiscSource.importUri(context, uri, Driver2Import::importDisc);
    }
}
