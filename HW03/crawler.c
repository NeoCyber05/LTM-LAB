#include "crawler.h"

#include <ctype.h>
#include <curl/curl.h>
#include <limits.h>
#include <libxml/HTMLparser.h>
#include <libxml/uri.h>
#include <libxml/tree.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAX_PAGE_BYTES (10U * 1024U * 1024U)
#define REQUEST_TIMEOUT_SECONDS 30L
#define YOUTUBE_SEARCH_URL "https://www.youtube.com/results?search_query=trending"
#define YOUTUBE_VIDEO_ID_LENGTH 11

typedef struct {
    char *data;
    size_t length;
    size_t capacity;
} PageBuffer;

typedef struct {
    char **items;
    size_t count;
} ItemList;

/**
 * @brief Lưu phần HTML nhận được vào bộ đệm có thể mở rộng.
 *
 * Giới hạn kích thước trang để một phản hồi bất thường không chiếm hết bộ nhớ.
 *
 * @param[in] data Dữ liệu do libcurl gửi tới.
 * @param[in] size Kích thước mỗi phần tử.
 * @param[in] count Số phần tử nhận được.
 * @param[in,out] buffer Bộ đệm của trang HTML.
 * @return Số byte đã nhận, hoặc 0 nếu vượt giới hạn hay không cấp phát được.
 */
static size_t receivePage(char *data, size_t size, size_t count, void *context) {
    PageBuffer *buffer = (PageBuffer *)context;
    size_t received;
    size_t required;
    size_t newCapacity;
    char *newData;

    if (size != 0 && count > (size_t)-1 / size) { // Tránh tràn khi nhân kích thước.
        return 0;
    }
    received = size * count;
    if (received > MAX_PAGE_BYTES - buffer->length) { // Giới hạn dung lượng trang.
        return 0;
    }

    required = buffer->length + received + 1;
    if (required > buffer->capacity) { // Chừa chỗ cho byte kết thúc chuỗi.
        newCapacity = buffer->capacity == 0 ? 4096 : buffer->capacity;
        while (newCapacity < required) { // Tăng bộ đệm theo cấp số nhân.
            newCapacity *= 2;
        }
        newData = (char *)realloc(buffer->data, newCapacity);
        if (newData == NULL) { // Giữ bộ đệm cũ nếu cấp phát lỗi.
            return 0;
        }
        buffer->data = newData;
        buffer->capacity = newCapacity;
    }

    memcpy(buffer->data + buffer->length, data, received);
    buffer->length += received;
    buffer->data[buffer->length] = '\0';
    return received;
}

/**
 * @brief Thêm một chuỗi vào danh sách và bỏ khoảng trắng thừa.
 *
 * Các text node thường bị ngắt bởi cấu trúc HTML; chuẩn hóa khoảng trắng giúp
 * mỗi dòng CSV dễ đọc và tránh tạo dòng rỗng.
 *
 * @param[in,out] list Danh sách cần bổ sung.
 * @param[in] value Chuỗi UTF-8 cần lưu.
 * @return 1 nếu xử lý thành công, ngược lại trả về 0.
 */
static int appendItem(ItemList *list, const char *value) {
    size_t inputIndex = 0;
    size_t outputIndex = 0;
    size_t length;
    int pendingSpace = 0;
    char *normalized;
    char **newItems;

    if (value == NULL) { // Bỏ qua mục không có nội dung.
        return 1;
    }
    length = strlen(value);
    normalized = (char *)malloc(length + 1);
    if (normalized == NULL) {
        return 0;
    }

    while (inputIndex < length) {
        unsigned char current = (unsigned char)value[inputIndex++];
        if (isspace(current)) { // Gộp khoảng trắng liên tiếp.
            pendingSpace = outputIndex > 0;
            continue;
        }
        if (pendingSpace) {
            normalized[outputIndex++] = ' ';
            pendingSpace = 0;
        }
        normalized[outputIndex++] = (char)current;
    }
    normalized[outputIndex] = '\0';
    if (outputIndex == 0) { // Không lưu dòng chỉ chứa khoảng trắng.
        free(normalized);
        return 1;
    }

    newItems = (char **)realloc(list->items,
                                (list->count + 1) * sizeof(char *));
    if (newItems == NULL) { // Không làm mất danh sách cũ khi cấp phát lỗi.
        free(normalized);
        return 0;
    }
    list->items = newItems;
    list->items[list->count++] = normalized;
    return 1;
}

/**
 * @brief So sánh dữ liệu để sắp xếp CSV theo thứ tự chữ cái.
 *
 * @param[in] left Phần tử thứ nhất.
 * @param[in] right Phần tử thứ hai.
 * @return Kết quả so sánh theo locale hiện tại.
 */
static int compareItems(const void *left, const void *right) {
    const char *leftText = *(const char *const *)left;
    const char *rightText = *(const char *const *)right;
    int comparison = strcasecmp(leftText, rightText); // Xếp chữ hoa và thường cùng nhóm.

    return comparison != 0 ? comparison : strcmp(leftText, rightText);
}

/**
 * @brief Ghi một trường theo quy tắc CSV, nhân đôi dấu nháy kép bên trong.
 *
 * @param[out] output Tệp CSV đang mở.
 * @param[in] value Nội dung trường.
 * @return 1 nếu ghi thành công, ngược lại trả về 0.
 */
static int writeCsvField(FILE *output, const char *value) {
    const char *cursor;

    if (fputc('"', output) == EOF) {
        return 0;
    }
    for (cursor = value; *cursor != '\0'; ++cursor) {
        if (*cursor == '"' && fputc('"', output) == EOF) { // Nhân đôi dấu nháy theo CSV.
            return 0;
        }
        if (fputc((unsigned char)*cursor, output) == EOF) {
            return 0;
        }
    }
    return fputs("\"\n", output) >= 0;
}

/**
 * @brief Sắp xếp và ghi danh sách một cột vào tệp CSV.
 *
 * Không thêm dòng tiêu đề để mỗi dòng chỉ chứa đúng một dữ liệu, giống các
 * tệp kết quả mẫu đi kèm HW03.
 *
 * @param[in] fileName Tên tệp CSV cần tạo.
 * @param[in,out] list Danh sách dữ liệu cần ghi.
 * @return 1 nếu ghi thành công, ngược lại trả về 0.
 */
static int writeCsvFile(const char *fileName, ItemList *list) {
    FILE *output;
    size_t i;
    int success = 1;

    if (list->count > 1) { // Chỉ sắp xếp khi có ít nhất hai mục.
        qsort(list->items, list->count, sizeof(char *), compareItems);
    }
    output = fopen(fileName, "w");
    if (output == NULL) { // Báo lỗi nếu không mở được file.
        perror(fileName);
        return 0;
    }

    for (i = 0; i < list->count; ++i) {
        if (!writeCsvField(output, list->items[i])) { // Dừng nếu ghi trường bị lỗi.
            success = 0;
            break;
        }
    }
    if (fclose(output) != 0) {
        success = 0;
    }
    return success;
}

/**
 * @brief Giải phóng danh sách dữ liệu đã thu thập.
 *
 * @param[in,out] list Danh sách cần giải phóng.
 */
static void freeItems(ItemList *list) {
    size_t i;

    for (i = 0; i < list->count; ++i) {
        free(list->items[i]);
    }
    free(list->items);
    list->items = NULL;
    list->count = 0;
}

/**
 * @brief Nhận diện URL video theo đường dẫn, không xét chuỗi trong query.
 *
 * @param[in] url URL cần kiểm tra.
 * @return 1 nếu URL có dạng video, ngược lại trả về 0.
 */
static int isVideoUrl(const char *url) {
    xmlURIPtr parsedUrl = xmlParseURI(url);
    const char *path;
    const char *extension;
    const char *query;
    int isVideo = 0;

    if (parsedUrl == NULL || parsedUrl->path == NULL) { // Bỏ qua URL không hợp lệ.
        xmlFreeURI(parsedUrl);
        return 0;
    }

    path = parsedUrl->path;
    extension = strrchr(path, '.'); // Chỉ xét phần mở rộng trong đường dẫn.
    if (extension != NULL &&
        (strcasecmp(extension, ".mp4") == 0 ||
         strcasecmp(extension, ".webm") == 0)) {
        isVideo = 1;
    } else if ((strncasecmp(path, "/shorts/", 8) == 0 && path[8] != '\0') ||
               (strncasecmp(path, "/embed/", 7) == 0 && path[7] != '\0')) {
        isVideo = 1;
    } else if (strcasecmp(path, "/watch") == 0) {
        query = parsedUrl->query;
        while (query != NULL && *query != '\0') {
            if (query[0] == 'v' && query[1] == '=' &&
                query[2] != '\0' && query[2] != '&') {
                isVideo = 1;
                break;
            }
            query = strchr(query, '&');
            if (query != NULL) {
                ++query;
            }
        }
    }

    xmlFreeURI(parsedUrl);
    return isVideo;
}

/**
 * @brief Gộp URL tương đối với địa chỉ trang hiện tại trước khi lưu.
 *
 * @param[in] rawUrl Giá trị href hoặc src lấy từ HTML.
 * @param[in] pageUrl URL cuối cùng của trang đã tải.
 * @param[out] absoluteUrl Danh sách nhận URL đã chuẩn hóa.
 * @return 1 nếu thêm thành công, ngược lại trả về 0.
 */
static int appendAbsoluteUrl(const xmlChar *rawUrl, const char *pageUrl,
                             ItemList *absoluteUrl) {
    xmlChar *resolvedUrl;
    int success;

    if (rawUrl == NULL || rawUrl[0] == '\0') {
        return 1;
    }
    resolvedUrl = xmlBuildURI(rawUrl, (const xmlChar *)pageUrl); // Ghép URL tương đối theo trang gốc.
    if (resolvedUrl == NULL) {
        return appendItem(absoluteUrl, (const char *)rawUrl);
    }
    success = appendItem(absoluteUrl, (const char *)resolvedUrl);
    xmlFree(resolvedUrl);
    return success;
}

/**
 * @brief Thu thập href, URL video và text node từ cây HTML.
 *
 * Bỏ qua script/style vì nội dung bên trong là mã nguồn hoặc CSS, không phải
 * văn bản người dùng nhìn thấy.
 *
 * @param[in] node Nút HTML hiện tại.
 * @param[in] pageUrl URL cuối cùng của trang.
 * @param[out] links Danh sách tất cả href.
 * @param[out] texts Danh sách text node.
 * @param[out] videos Danh sách URL video.
 * @return 1 nếu thu thập thành công, ngược lại trả về 0.
 */
static int collectPageData(xmlNode *node, const char *pageUrl,
                           ItemList *links, ItemList *texts,
                           ItemList *videos) {
    xmlNode *current;

    for (current = node; current != NULL; current = current->next) {
        xmlChar *value;
        int videoElement = 0;

        if (current->type == XML_ELEMENT_NODE &&
            (xmlStrcasecmp(current->name, BAD_CAST "script") == 0 ||
             xmlStrcasecmp(current->name, BAD_CAST "style") == 0 ||
             xmlStrcasecmp(current->name, BAD_CAST "noscript") == 0)) { // Bỏ mã và nội dung ẩn.
            continue;
        }

        if (current->type == XML_TEXT_NODE ||
            current->type == XML_CDATA_SECTION_NODE) {
            if (!appendItem(texts, (const char *)current->content)) { // Lưu đoạn chữ đã chuẩn hóa.
                return 0;
            }
        }

        if (current->type == XML_ELEMENT_NODE) {
            value = xmlGetProp(current, BAD_CAST "href"); // Đọc liên kết của phần tử.
            if (value != NULL) {
                if (!appendAbsoluteUrl(value, pageUrl, links) ||
                    (isVideoUrl((const char *)value) &&
                     !appendAbsoluteUrl(value, pageUrl, videos))) {
                    xmlFree(value);
                    return 0;
                }
                xmlFree(value);
            }

            /* <source> cũng có trong audio; chỉ nhận khi thuộc <video>. */
            videoElement = xmlStrcasecmp(current->name, BAD_CAST "video") == 0 ||
                           (xmlStrcasecmp(current->name, BAD_CAST "source") == 0 &&
                            current->parent != NULL &&
                            current->parent->type == XML_ELEMENT_NODE &&
                            xmlStrcasecmp(current->parent->name,
                                          BAD_CAST "video") == 0);
            if (videoElement ||
                xmlStrcasecmp(current->name, BAD_CAST "iframe") == 0) {
                value = xmlGetProp(current, BAD_CAST "src");
                if (value != NULL) {
                    /* Iframe có thể dùng để đăng nhập, chỉ nhận URL video. */
                    if ((videoElement || isVideoUrl((const char *)value)) &&
                        !appendAbsoluteUrl(value, pageUrl, videos)) {
                        xmlFree(value);
                        return 0;
                    }
                    xmlFree(value);
                }
            }
        }

        if (!collectPageData(current->children, pageUrl, links,
                             texts, videos)) {
            return 0;
        }
    }
    return 1;
}

/**
 * @brief Kiểm tra URL trang có thuộc YouTube hay không.
 * @param[in] pageUrl URL trang đã tải.
 * @return 1 nếu thuộc YouTube, ngược lại trả về 0.
 */
static int isYoutubePage(const char *pageUrl) {
    xmlURIPtr parsedUrl = xmlParseURI(pageUrl);
    int result = parsedUrl != NULL && parsedUrl->server != NULL &&
                 (strcasecmp(parsedUrl->server, "youtube.com") == 0 ||
                  strcasecmp(parsedUrl->server, "www.youtube.com") == 0);

    if (parsedUrl != NULL) {
        xmlFreeURI(parsedUrl);
    }
    return result;
}

/**
 * @brief Lấy video thường và Shorts từ dữ liệu YouTube nhúng vào HTML.
 *
 * Trang tìm kiếm chứa dữ liệu này trong script, ngoài cây thẻ HTML hiển thị.
 * Chỉ nhận ID đủ 11 ký tự để tránh ghi URL không phải video.
 *
 * @param[in] html HTML YouTube cần đọc.
 * @param[in,out] videos Danh sách URL video.
 * @return 1 nếu xử lý thành công, ngược lại trả về 0.
 */
static int collectYoutubeVideos(const char *html, ItemList *videos) {
    static const char *markers[] = {
        "\"url\":\"/shorts/", // URL điều hướng Shorts.
        "\"videoRenderer\":{\"videoId\":\"" // ID video thường.
    };
    static const char *formats[] = {
        "https://www.youtube.com/shorts/%.11s",
        "https://www.youtube.com/watch?v=%.11s"
    };
    size_t type;

    if (html == NULL) {
        return 1;
    }
    for (type = 0; type < 2; ++type) {
        const char *cursor = html;

        while ((cursor = strstr(cursor, markers[type])) != NULL) {
            char videoUrl[64];
            size_t index;
            int duplicate = 0;

            cursor += strlen(markers[type]); // Chuyển tới ký tự đầu của ID.
            for (index = 0; index < YOUTUBE_VIDEO_ID_LENGTH; ++index) {
                unsigned char letter = (unsigned char)cursor[index];
                if (!isalnum(letter) && letter != '_' && letter != '-') {
                    break;
                }
            }
            if (index != YOUTUBE_VIDEO_ID_LENGTH ||
                cursor[YOUTUBE_VIDEO_ID_LENGTH] != '"') {
                continue;
            }
            snprintf(videoUrl, sizeof(videoUrl), formats[type], cursor);
            for (index = 0; index < videos->count; ++index) {
                if (strcmp(videos->items[index], videoUrl) == 0) {
                    duplicate = 1;
                    break;
                }
            }
            if (!duplicate && !appendItem(videos, videoUrl)) { // Bỏ qua URL đã có.
                return 0;
            }
        }
    }
    return 1;
}

/**
 * @brief Phân tích HTML đã tải và ghi link, text, video thành các tệp CSV.
 *
 * @param[in] html Nội dung HTML UTF-8.
 * @param[in] htmlLength Số byte hợp lệ trong html.
 * @param[in] pageUrl URL gốc dùng để xử lý đường dẫn tương đối.
 * @return 1 nếu ghi thành công, ngược lại trả về 0.
 */
static int parseHtmlToCsvWithYoutube(const char *html, size_t htmlLength,
                                     const char *pageUrl,
                                     const char *youtubeSearchHtml) {
    ItemList links = {NULL, 0};
    ItemList texts = {NULL, 0};
    ItemList videos = {NULL, 0};
    xmlDoc *document;
    int success = 0;

    if (html == NULL || htmlLength == 0 || htmlLength > INT_MAX ||
        pageUrl == NULL) {
        return 0;
    }

    document = htmlReadMemory(html, (int)htmlLength, pageUrl, NULL,
                              HTML_PARSE_RECOVER | HTML_PARSE_NOERROR |
                              HTML_PARSE_NOWARNING | HTML_PARSE_NONET);
    if (document == NULL) { // Không tiếp tục nếu HTML không phân tích được.
        return 0;
    }

    if (collectPageData(xmlDocGetRootElement(document), pageUrl,
                        &links, &texts, &videos) &&
        (!isYoutubePage(pageUrl) || // YouTube còn nhúng danh sách video trong script.
         (collectYoutubeVideos(html, &videos) &&
          collectYoutubeVideos(youtubeSearchHtml, &videos))) &&
        writeCsvFile("links.csv", &links) &&
        writeCsvFile("texts.csv", &texts) &&
        writeCsvFile("videos.csv", &videos)) {
        printf("Đã lưu %zu link, %zu text và %zu video.\n",
               links.count, texts.count, videos.count);
        success = 1;
    }

    xmlFreeDoc(document);
    freeItems(&links);
    freeItems(&texts);
    freeItems(&videos);
    return success;
}

int parseHtmlToCsv(const char *html, size_t htmlLength, const char *pageUrl) {
    return parseHtmlToCsvWithYoutube(html, htmlLength, pageUrl, NULL);
}

/**
 * @brief Tải trang chủ bằng HTTPS, trích xuất nội dung và ghi ba tệp CSV.
 *
 * @param[in] domain Tên miền đã phân giải và kiểm tra an toàn.
 * @return 1 nếu hoàn tất, ngược lại trả về 0.
 */
int crawlWebsite(const char *domain) {
    CURL *curl;
    CURLcode curlResult;
    PageBuffer page = {NULL, 0, 0};
    PageBuffer youtubeSearch = {NULL, 0, 0};
    char *pageUrl;
    char *effectiveUrl = NULL;
    char *effectiveUrlValue = NULL;
    size_t urlLength;
    int success = 0;

    urlLength = strlen(domain) + sizeof("https:///"); // Chừa chỗ cho giao thức và NUL.
    pageUrl = (char *)malloc(urlLength);
    if (pageUrl == NULL) {
        return 0;
    }
    snprintf(pageUrl, urlLength, "https://%s/", domain);

    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) { // Khởi tạo thư viện trước request.
        fprintf(stderr, "Không khởi tạo được libcurl.\n");
        free(pageUrl);
        return 0;
    }
    curl = curl_easy_init();
    if (curl == NULL) { // Không có handle để gửi HTTP request.
        fprintf(stderr, "Không tạo được yêu cầu HTTP.\n");
        goto cleanup;
    }

    curl_easy_setopt(curl, CURLOPT_URL, pageUrl);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L); // Theo chuyển hướng của máy chủ.
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, REQUEST_TIMEOUT_SECONDS); // Giới hạn thời gian chờ.
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "HW03-Web-Crawler/1.0");
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receivePage);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &page);

    curlResult = curl_easy_perform(curl);
    if (curlResult != CURLE_OK) { // Báo lỗi mạng thay vì parse trang rỗng.
        fprintf(stderr, "Không tải được trang: %s\n",
                curl_easy_strerror(curlResult));
        curl_easy_cleanup(curl);
        goto cleanup;
    }
    if (page.length == 0) {
        fprintf(stderr, "Trang không trả về nội dung HTML.\n");
        curl_easy_cleanup(curl);
        goto cleanup;
    }
    if (curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL,
                          &effectiveUrlValue) == CURLE_OK &&
        effectiveUrlValue != NULL) {
        effectiveUrl = strdup(effectiveUrlValue);
    }
    if (effectiveUrl == NULL) {
        effectiveUrl = strdup(pageUrl);
    }
    if (effectiveUrl == NULL) {
        curl_easy_cleanup(curl);
        fprintf(stderr, "Không đủ bộ nhớ để lưu địa chỉ trang.\n");
        goto cleanup;
    }
    if (isYoutubePage(effectiveUrl)) { // Tải thêm nguồn có danh sách video YouTube.
        curl_easy_setopt(curl, CURLOPT_URL, YOUTUBE_SEARCH_URL);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &youtubeSearch); // Tách bộ đệm trang tìm kiếm.
        curlResult = curl_easy_perform(curl);
        if (curlResult != CURLE_OK || youtubeSearch.length == 0) { // Cần HTML tìm kiếm để lấy video.
            fprintf(stderr, "Không tải được video YouTube: %s\n",
                    curl_easy_strerror(curlResult));
            curl_easy_cleanup(curl);
            goto cleanup;
        }
    }
    curl_easy_cleanup(curl);
    if (!parseHtmlToCsvWithYoutube(page.data, page.length, effectiveUrl,
                                   youtubeSearch.data)) {
        fprintf(stderr, "Không phân tích hoặc ghi được dữ liệu HTML.\n");
        goto cleanup;
    }

    success = 1;

cleanup:
    free(page.data);
    free(youtubeSearch.data);
    free(pageUrl);
    free(effectiveUrl);
    curl_global_cleanup();
    return success;
}
