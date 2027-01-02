package io.github.bros35;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;

import org.libsdl.app.SDLActivity;

// SDL's activity, with the libraries the runtime (libmain.so, which holds SDL_main) needs loaded first
public class PrimeActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] {"c++_shared", "SDL3", "avutil", "swscale", "avcodec", "avformat", "main"};
    }

    // From the bug reports (runtime/report.c http, on its own thread; Android has no curl): an HTTPS request with these
    // headers (one a line, "Name: value") and the body in the file bodyPath ("": none), the answer's body (an error's
    // too) written to outPath. The status, or -1 when there was no answer.
    public static int httpRequest(String method, String url, String headers, String bodyPath, String outPath) {
        HttpURLConnection c = null;
        try {
            c = (HttpURLConnection) new URL(url).openConnection();
            c.setRequestMethod(method);
            c.setConnectTimeout(20000);
            c.setReadTimeout(120000);
            for (String line : headers.split("\n")) {
                final int colon = line.indexOf(':');
                if (colon > 0) c.setRequestProperty(line.substring(0, colon).trim(), line.substring(colon + 1).trim());
            }
            if (!bodyPath.isEmpty()) {
                final File body = new File(bodyPath);
                c.setDoOutput(true);
                c.setFixedLengthStreamingMode(body.length());
                try (InputStream in = new FileInputStream(body); OutputStream out = c.getOutputStream()) {
                    copy(in, out);
                }
            }
            final int status = c.getResponseCode();
            try (InputStream in = status >= 400 ? c.getErrorStream() : c.getInputStream();
                 OutputStream out = new FileOutputStream(outPath)) {
                if (in != null) copy(in, out);
            }
            return status;
        } catch (IOException | RuntimeException e) {
            return -1;
        } finally {
            if (c != null) c.disconnect();
        }
    }

    private static void copy(InputStream in, OutputStream out) throws IOException {
        final byte[] b = new byte[65536];
        for (int n; (n = in.read(b)) > 0;) out.write(b, 0, n);
    }
}
