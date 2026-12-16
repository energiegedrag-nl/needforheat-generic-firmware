#include <util/http_util.hpp>

#include <util/delay.hpp>
#include <util/nvs.hpp>

constexpr int HTTPS_CONNECTION_RETRIES = 10;
constexpr int HTTPS_RETRY_WAIT_MS = 1 * 1000; // 1 second.

namespace HTTPUtil
{
    namespace
    {
        const char *TAG = "HTTPUtil";

        headers_t bufferedHeaders;

        esp_err_t HTTPEventHandler(esp_http_client_event_t *evt)
        {
            switch (evt->event_id)
            {
            case HTTP_EVENT_ERROR:
                ESP_LOGD(TAG, "HTTP_EVENT_ERROR");
                break;
            case HTTP_EVENT_ON_CONNECTED:
                ESP_LOGD(TAG, "HTTP_EVENT_ON_CONNECTED");
                break;
            case HTTP_EVENT_HEADER_SENT:
                ESP_LOGD(TAG, "HTTP_EVENT_HEADER_SENT");
                break;
            case HTTP_EVENT_ON_HEADER:
                ESP_LOGD(TAG, "HTTP_EVENT_ON_HEADER, key=%s, value=%s", evt->header_key, evt->header_value);
                bufferedHeaders[evt->header_key] = evt->header_value;
                break;
            case HTTP_EVENT_ON_DATA:
                ESP_LOGD(TAG, "HTTP_EVENT_ON_DATA, len=%d", evt->data_len);
                break;
            case HTTP_EVENT_ON_FINISH:
                ESP_LOGD(TAG, "HTTP_EVENT_ON_FINISH");
                break;
            case HTTP_EVENT_DISCONNECTED:
                ESP_LOGD(TAG, "HTTP_EVENT_DISCONNECTED");
                break;
            default: // ESP-IDF 5+: also ON_HEADERS_COMPLETE, ON_STATUS_CODE, REDIRECT
                break;
            }
            return ESP_OK;
        }

        // Transport error (no HTTP status received). Distinct from real HTTP status codes like 400.
        constexpr int HTTP_TRANSPORT_ERROR = -1;

        // Why the last request returned HTTP_TRANSPORT_ERROR (ESP_OK when it got a status): for the device menu.
        esp_err_t s_lastTransportError = ESP_OK;

        int Cleanup(esp_http_client_handle_t &client, esp_err_t why)
        {
            s_lastTransportError = why != ESP_OK ? why : ESP_FAIL;
            esp_http_client_cleanup(client);
            return HTTP_TRANSPORT_ERROR;
        }
    }

    int HTTPRequest(esp_http_client_config_t config, headers_t &headersReceive, buffer_t &dataReceive, headers_t headersSend, buffer_t dataSend)
    {
        esp_err_t err = ESP_OK;

        // Make sure there are no headers buffered.
        bufferedHeaders.clear();
        s_lastTransportError = ESP_OK;

        // Attach HTTPEventHandler. Only used to capture received headers.
        config.event_handler = HTTPEventHandler;

        auto client = esp_http_client_init(&config);

        for (auto const &header : headersSend)
        {
            err = esp_http_client_set_header(client, header.first.c_str(), header.second.c_str());
            Error::CheckAppendName(err, TAG, "An error occured when setting header");
        }

        // Check if provisioning is done.
        // Use this info to skip retries if provisioning is not done.
        uint32_t postProvisioningDone = 0;
        NVS::Get("nfh_storage", "ppDone", postProvisioningDone);

        for (int tries = 1; tries <= HTTPS_CONNECTION_RETRIES; tries++)
        {
            err = esp_http_client_open(client, dataSend.size());
            if (err == ESP_OK)
                break;

            ESP_LOGE(TAG,
                     "Failed to open HTTP(S) connection %s (%d/%d) at %s",
                     esp_err_to_name(err),
                     tries,
                     HTTPS_CONNECTION_RETRIES,
                     esp_log_system_timestamp());

            // Don't retry. We need to finish provisioning quickly.
            if (postProvisioningDone == 0)
                break;

            vTaskDelay(Delay::MilliSeconds(HTTPS_RETRY_WAIT_MS));
        }

        if (err != ESP_OK)
        {
            // We were not able to connect after HTTPS_CONNECTION_RETRIES.
            // Do not reboot: that threw away all buffered measurements and caused reboot loops
            // while the server or the internet connection was down. Callers keep their data
            // and try again at the next scheduled moment.
            ESP_LOGE(TAG, "Giving up this request; the caller will retry later.");
            return Cleanup(client, err);
        }

        if (dataSend.size() > 0)
        {
            auto bytesSent = esp_http_client_write(client, dataSend.data(), dataSend.size());
            if (bytesSent < dataSend.size())
            {
                ESP_LOGE(TAG, "Not all data was written.");
                return Cleanup(client, ESP_ERR_HTTP_WRITE_DATA);
            }
        }

        auto contentLength = esp_http_client_fetch_headers(client);
        if (contentLength < 0)
        {
            // fetch_headers returns ESP_FAIL or an ESP_ERR_HTTP_* code (negative) instead of a length.
            esp_err_t why = static_cast<esp_err_t>(contentLength);
            ESP_LOGE(TAG, "An error occured when fetching headers: %s", esp_err_to_name(why));
            return Cleanup(client, why);
        }

        // Reserve memory for response + null-termination char.
        dataReceive.resize(contentLength + 1);

        auto bytesReceived = esp_http_client_read_response(client, &dataReceive[0], contentLength);

        // Append null-termination char.
        // dataReceive.emplace_back('\0');

        if (bytesReceived != contentLength)
        {
            ESP_LOGE(TAG, "An error occured when reading response. Expected %d but received %d", contentLength, bytesReceived);
            return Cleanup(client, ESP_ERR_INVALID_SIZE);
        }

        // copy buffered headers from HTTPEventHandler.
        headersReceive = bufferedHeaders;

        auto statusCode = esp_http_client_get_status_code(client);

        err = esp_http_client_cleanup(client);
        Error::CheckAppendName(err, TAG, "An error occured when cleaning up HTTP client");

        return statusCode;
    }

    int HTTPRequest(esp_http_client_config_t config, headers_t &headersReceive, buffer_t &dataReceive, headers_t headersSend)
    {
        buffer_t data;

        return HTTPRequest(config, headersReceive, dataReceive, headersSend, data);
    }

    int HTTPRequest(esp_http_client_config_t config, headers_t &headersReceive, buffer_t &dataReceive)
    {
        buffer_t data;
        headers_t headers;

        return HTTPRequest(config, headersReceive, dataReceive, headers, data);
    }

    esp_err_t LastTransportError()
    {
        return s_lastTransportError;
    }
}
