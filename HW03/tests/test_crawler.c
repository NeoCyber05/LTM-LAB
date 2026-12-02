#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "crawler.h"

static int fileMatches(const char *fileName, const char *expected) {
    char actual[1024];
    size_t bytesRead;
    FILE *input = fopen(fileName, "rb");

    if (input == NULL) {
        return 0;
    }
    bytesRead = fread(actual, 1, sizeof(actual) - 1, input);
    actual[bytesRead] = '\0';
    if (ferror(input) || fgetc(input) != EOF) {
        fclose(input);
        return 0;
    }
    fclose(input);
    return strcmp(actual, expected) == 0;
}

int main(void) {
    static const char html[] =
        "<html><body>"
        "<a href=\"/z\">Zulu</a>"
        "<a href=\"/a\">Alpha</a>"
        "<a href=\"/Apple\"></a>"
        "<a href=\"/apple\"></a>"
        "<a href=\"/Banana\"></a>"
        "<a href=\"/clip.webm?token=1\">WebM</a>"
        "<a href=\"/manifest.webmanifest\">Manifest</a>"
        "<a href=\"/shorts/xyz\">Short</a>"
        "<a href=\"https://www.youtube.com/watch?v=abc\">Watch</a>"
        "<p>Say &quot;hello&quot;</p>"
        "<p>apple</p><p>Banana</p><p>Apple</p>"
        "<iframe src=\"https://accounts.google.com/ServiceLogin?service=youtube\"></iframe>"
        "<iframe src=\"https://accounts.google.com/ServiceLogin?continue=https://www.youtube.com/watch?v=abc\"></iframe>"
        "<iframe src=\"/embed/id\"></iframe>"
        "<video src=\"/movie.mp4\"></video>"
        "<video src=\"/Apple.mp4\"></video>"
        "<video src=\"/apple.mp4\"></video>"
        "<video src=\"/Banana.mp4\"></video>"
        "<video><source src=\"/stream?id=1\"></video>"
        "<audio><source src=\"/voice.mp3\"></audio>"
        "</body></html>";
    static const char expectedLinks[] =
        "\"https://example.test/a\"\n"
        "\"https://example.test/Apple\"\n"
        "\"https://example.test/apple\"\n"
        "\"https://example.test/Banana\"\n"
        "\"https://example.test/clip.webm?token=1\"\n"
        "\"https://example.test/manifest.webmanifest\"\n"
        "\"https://example.test/shorts/xyz\"\n"
        "\"https://example.test/z\"\n"
        "\"https://www.youtube.com/watch?v=abc\"\n";
    static const char expectedTexts[] =
        "\"Alpha\"\n"
        "\"Apple\"\n"
        "\"apple\"\n"
        "\"Banana\"\n"
        "\"Manifest\"\n"
        "\"Say \"\"hello\"\"\"\n"
        "\"Short\"\n"
        "\"Watch\"\n"
        "\"WebM\"\n"
        "\"Zulu\"\n";
    static const char expectedVideos[] =
        "\"https://example.test/Apple.mp4\"\n"
        "\"https://example.test/apple.mp4\"\n"
        "\"https://example.test/Banana.mp4\"\n"
        "\"https://example.test/clip.webm?token=1\"\n"
        "\"https://example.test/embed/id\"\n"
        "\"https://example.test/movie.mp4\"\n"
        "\"https://example.test/shorts/xyz\"\n"
        "\"https://example.test/stream?id=1\"\n"
        "\"https://www.youtube.com/watch?v=abc\"\n";
    static const char youtubeHtml[] =
        "<html><script>var ytInitialData = {\"videoRenderer\":"
        "{\"videoId\":\"abcdefghijk\"},"
        "\"commandMetadata\":{\"url\":\"/shorts/1234567890A\"},"
        "\"badUrl\":{\"url\":\"/shorts/short\"}};"
        "</script></html>";
    static const char expectedYoutubeVideo[] =
        "\"https://www.youtube.com/shorts/1234567890A\"\n"
        "\"https://www.youtube.com/watch?v=abcdefghijk\"\n";
    char originalDirectory[PATH_MAX];
    char temporaryDirectory[] = "/tmp/hw03-test-XXXXXX";
    int success = 0;

    if (getcwd(originalDirectory, sizeof(originalDirectory)) == NULL ||
        mkdtemp(temporaryDirectory) == NULL ||
        chdir(temporaryDirectory) != 0) { // Cách ly CSV test khỏi thư mục bài tập.
        perror("test setup");
        return 1;
    }

    if (!parseHtmlToCsv(html, sizeof(html) - 1, "https://example.test/")) {
        fprintf(stderr, "HTML fixture should be parsed.\n");
        goto cleanup;
    }
    if (!fileMatches("links.csv", expectedLinks) ||
        !fileMatches("texts.csv", expectedTexts) ||
        !fileMatches("videos.csv", expectedVideos)) { // So sánh nội dung và thứ tự CSV.
        fprintf(stderr, "CSV output did not match the sorted fixture.\n");
        goto cleanup;
    }
    if (!parseHtmlToCsv(youtubeHtml, sizeof(youtubeHtml) - 1,
                        "https://www.youtube.com/") ||
        !fileMatches("videos.csv", expectedYoutubeVideo)) { // Kiểm tra videoRenderer và Shorts.
        fprintf(stderr, "YouTube videos or Shorts were not extracted.\n");
        goto cleanup;
    }

    puts("PASS: extracts sorted CSV, YouTube videos and Shorts");
    success = 1;

cleanup:
    unlink("links.csv");
    unlink("texts.csv");
    unlink("videos.csv");
    if (chdir(originalDirectory) != 0 || rmdir(temporaryDirectory) != 0) {
        perror("test cleanup");
        return 1;
    }
    return success ? 0 : 1;
}
