#include <iostream>
#include <string>
#include <cstdlib>
#include <unistd.h>
#include <ctime>

extern "C" {
    #include <opentelemetry-c-wrapper/include.h>
}

bool call_upstream_bank_api(double amount) {
    std::cout << "[Bank API] Processing payment of $" << amount << "..." << std::endl;
    usleep(450000);
    return (rand() % 10 != 0);
}

int main() {
    char *err = NULL;

    if (access("otel-cfg-grpc.yml", R_OK) != 0) {
        std::cerr << "CRITICAL ERROR: Cannot read 'otel-cfg.yml' in current directory!" << std::endl;
        return 1;
    }

    std::cout << "Initializing OTel Configuration..." << std::endl;
    
    // Parse the empty file. This will succeed (return 0) safely.
    int init_ret = otelc_init("otel-cfg-grpc.yml", &err);
    if (init_ret != OTELC_RET_OK) {
        std::cerr << "FATAL: otelc_init failed with internal return code: " << init_ret << std::endl;
        if (err) {
            std::cerr << "Parser error details: " << err << std::endl;
            free(err);
        }
        return 1;
    }

    struct otelc_tracer *tracer = otelc_tracer_create(&err);
    if (!tracer) {
        std::cerr << "Tracer allocation failed: " << (err ? err : "Unknown") << std::endl;
        if (err) free(err);
        return 1;
    }

    if (!tracer->ops || !tracer->ops->start) {
        std::cerr << "CRITICAL: Tracer ops vtable or start function pointer is NULL!" << std::endl;
        return 1;
    }

    // This will now successfully boot up (return 0) because the C++ engine
    // will pick up the valid "ostream" environment parameters instead of broken YAML definitions.
    int start_ret = tracer->ops->start(tracer);
    if (start_ret != OTELC_RET_OK) {
        std::cerr << "FATAL: tracer->ops->start failed with code: " << start_ret << std::endl;
        if (tracer->err) {
            std::cerr << "Error details: " << tracer->err << std::endl;
        }
        otelc_deinit(&tracer, NULL, NULL);
        return 1;
    }

    std::cout << "Legacy Payment Gateway Active and Verified!" << std::endl;

    // --- START OF BUSINESS LOGIC TRANSACTIONS ---
    for (int i = 0; i < 3; ++i) {
        double transaction_amount = 45.50 + (i * 20);
        struct otelc_span *span = tracer->ops->start_span(tracer, "ProcessPayment");

        if (!span || !span->ops) {
            std::cerr << "[Warning] Transaction #" << i << ": Span allocation returned NULL. Skipping telemetry." << std::endl;
            call_upstream_bank_api(transaction_amount); 
            continue;
        }

        bool success = call_upstream_bank_api(transaction_amount);

        if (success) {
            std::cout << "[Gateway] Transaction #" << i << " SUCCEEDED." << std::endl;
            span->ops->set_status(span, OTELC_SPAN_STATUS_OK, "Payment settled successfully");
        } else {
            std::cerr << "[Gateway] Transaction #" << i << " FAILED." << std::endl;
            span->ops->set_status(span, OTELC_SPAN_STATUS_ERROR, "Bank declined transaction");

            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            span->ops->add_event_kv_n(span, "payment_gateway_timeout", &ts, NULL, 0);
        }

        span->ops->end(&span);
    }
    // --- END OF BUSINESS LOGIC TRANSACTIONS ---

    std::cout << "Flushing telemetry and shutting down gracefully..." << std::endl;
    otelc_deinit(&tracer, NULL, NULL);

    return 0;
}
