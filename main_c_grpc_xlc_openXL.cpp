#include <iostream>
#include <string>
#include <cstdlib>
#include <unistd.h>
#include <ctime>

// Conditional compilation based on USE_OTEL_CPP_DIRECT macro
#ifdef USE_OTEL_CPP_DIRECT
    // Direct C++ OpenTelemetry API/SDK includes
    #include "opentelemetry/trace/provider.h"
    #include "opentelemetry/sdk/trace/simple_processor.h"
    #include "opentelemetry/sdk/trace/tracer_provider.h"
    #include "opentelemetry/exporters/ostream/span_exporter.h"
    #include "opentelemetry/sdk/resource/resource.h"
    #include "opentelemetry/semconv/service_attributes.h"
    
    namespace trace_api = opentelemetry::trace;
    namespace trace_sdk = opentelemetry::sdk::trace;
    namespace resource = opentelemetry::sdk::resource;
    namespace nostd = opentelemetry::nostd;
    namespace semconv = opentelemetry::semconv;
    
    // Global tracer pointer for C++ API
    nostd::shared_ptr<trace_api::Tracer> g_tracer;
#else
    // C wrapper includes for legacy xlC compiler
    extern "C" {
        #include <opentelemetry-c-wrapper/include.h>
    }
    
    // Global tracer pointer for C wrapper
    struct otelc_tracer *g_tracer = NULL;
#endif

// Business logic function (compiler-agnostic)
bool call_upstream_bank_api(double amount) {
    std::cout << "[Bank API] Processing payment of $" << amount << "..." << std::endl;
    usleep(450000);
    return (rand() % 10 != 0);
}

#ifdef USE_OTEL_CPP_DIRECT
// ============================================================================
// OpenTelemetry C++ API Direct Implementation
// ============================================================================

bool initialize_otel_cpp() {
    try {
        // Create ostream exporter
        auto exporter = std::unique_ptr<trace_sdk::SpanExporter>(
            new opentelemetry::exporter::trace::OStreamSpanExporter);
        
        // Create simple processor
        auto processor = std::unique_ptr<trace_sdk::SpanProcessor>(
            new trace_sdk::SimpleSpanProcessor(std::move(exporter)));
        
        // Create resource with service name
        auto resource_attributes = resource::ResourceAttributes{
            {semconv::service::kServiceName, "gateway-grpc-service"},
            {semconv::service::kServiceVersion, "1.0.0"}
        };
        auto resource = resource::Resource::Create(resource_attributes);
        
        // Create tracer provider
        auto provider = nostd::shared_ptr<trace_api::TracerProvider>(
            new trace_sdk::TracerProvider(std::move(processor), resource));
        
        // Set global tracer provider
        trace_api::Provider::SetTracerProvider(provider);
        
        // Get tracer instance
        g_tracer = provider->GetTracer("gateway-grpc-tracer", "1.0.0");
        
        std::cout << "OpenTelemetry C++ API initialized successfully" << std::endl;
        return true;
    } catch (const std::exception& e) {
        std::cerr << "Failed to initialize OpenTelemetry C++ API: " << e.what() << std::endl;
        return false;
    }
}

void shutdown_otel_cpp() {
    // Cleanup is handled by shared_ptr destructors
    std::cout << "OpenTelemetry C++ API shutdown complete" << std::endl;
}

void process_transaction_cpp(int transaction_id, double amount) {
    // Start span
    auto span = g_tracer->StartSpan("ProcessPayment");
    auto scope = g_tracer->WithActiveSpan(span);
    
    // Add attributes
    span->SetAttribute("transaction.id", transaction_id);
    span->SetAttribute("transaction.amount", amount);
    
    // Call business logic
    bool success = call_upstream_bank_api(amount);
    
    if (success) {
        std::cout << "[Gateway] Transaction #" << transaction_id << " SUCCEEDED." << std::endl;
        span->SetStatus(trace_api::StatusCode::kOk, "Payment settled successfully");
    } else {
        std::cerr << "[Gateway] Transaction #" << transaction_id << " FAILED." << std::endl;
        span->SetStatus(trace_api::StatusCode::kError, "Bank declined transaction");
        
        // Add event for failure
        span->AddEvent("payment_gateway_timeout");
    }
    
    // Span ends when it goes out of scope
    span->End();
}

#else
// ============================================================================
// OpenTelemetry C Wrapper Implementation
// ============================================================================

bool initialize_otel_c_wrapper() {
    char *err = NULL;

    if (access("otel-cfg-grpc.yml", R_OK) != 0) {
        std::cerr << "CRITICAL ERROR: Cannot read 'otel-cfg-grpc.yml' in current directory!" << std::endl;
        return false;
    }

    std::cout << "Initializing OTel Configuration..." << std::endl;
    
    // Parse the configuration file
    int init_ret = otelc_init("otel-cfg-grpc.yml", &err);
    if (init_ret != OTELC_RET_OK) {
        std::cerr << "FATAL: otelc_init failed with internal return code: " << init_ret << std::endl;
        if (err) {
            std::cerr << "Parser error details: " << err << std::endl;
            free(err);
        }
        return false;
    }

    g_tracer = otelc_tracer_create(&err);
    if (!g_tracer) {
        std::cerr << "Tracer allocation failed: " << (err ? err : "Unknown") << std::endl;
        if (err) free(err);
        return false;
    }

    if (!g_tracer->ops || !g_tracer->ops->start) {
        std::cerr << "CRITICAL: Tracer ops vtable or start function pointer is NULL!" << std::endl;
        return false;
    }

    int start_ret = g_tracer->ops->start(g_tracer);
    if (start_ret != OTELC_RET_OK) {
        std::cerr << "FATAL: tracer->ops->start failed with code: " << start_ret << std::endl;
        if (g_tracer->err) {
            std::cerr << "Error details: " << g_tracer->err << std::endl;
        }
        otelc_deinit(&g_tracer, NULL, NULL);
        return false;
    }

    std::cout << "OpenTelemetry C wrapper initialized successfully" << std::endl;
    return true;
}

void shutdown_otel_c_wrapper() {
    std::cout << "Flushing telemetry and shutting down gracefully..." << std::endl;
    otelc_deinit(&g_tracer, NULL, NULL);
}

void process_transaction_c_wrapper(int transaction_id, double amount) {
    struct otelc_span *span = g_tracer->ops->start_span(g_tracer, "ProcessPayment");

    if (!span || !span->ops) {
        std::cerr << "[Warning] Transaction #" << transaction_id 
                  << ": Span allocation returned NULL. Skipping telemetry." << std::endl;
        call_upstream_bank_api(amount); 
        return;
    }

    bool success = call_upstream_bank_api(amount);

    if (success) {
        std::cout << "[Gateway] Transaction #" << transaction_id << " SUCCEEDED." << std::endl;
        span->ops->set_status(span, OTELC_SPAN_STATUS_OK, "Payment settled successfully");
    } else {
        std::cerr << "[Gateway] Transaction #" << transaction_id << " FAILED." << std::endl;
        span->ops->set_status(span, OTELC_SPAN_STATUS_ERROR, "Bank declined transaction");

        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        span->ops->add_event_kv_n(span, "payment_gateway_timeout", &ts, NULL, 0);
    }

    span->ops->end(&span);
}

#endif

// ============================================================================
// Main Function - Unified Entry Point
// ============================================================================

int main() {
    std::cout << "=== Legacy Payment Gateway Starting ===" << std::endl;
    
#ifdef USE_OTEL_CPP_DIRECT
    std::cout << "Compilation Mode: OpenTelemetry C++ API (Direct)" << std::endl;
    
    if (!initialize_otel_cpp()) {
        std::cerr << "Failed to initialize OpenTelemetry" << std::endl;
        return 1;
    }
    
    std::cout << "Legacy Payment Gateway Active and Verified!" << std::endl;
    
    // Process transactions using C++ API
    for (int i = 0; i < 3; ++i) {
        double transaction_amount = 45.50 + (i * 20);
        process_transaction_cpp(i, transaction_amount);
    }
    
    shutdown_otel_cpp();
    
#else
    std::cout << "Compilation Mode: OpenTelemetry C Wrapper" << std::endl;
    
    if (!initialize_otel_c_wrapper()) {
        std::cerr << "Failed to initialize OpenTelemetry" << std::endl;
        return 1;
    }
    
    std::cout << "Legacy Payment Gateway Active and Verified!" << std::endl;
    
    // Process transactions using C wrapper
    for (int i = 0; i < 3; ++i) {
        double transaction_amount = 45.50 + (i * 20);
        process_transaction_c_wrapper(i, transaction_amount);
    }
    
    shutdown_otel_c_wrapper();
    
#endif

    std::cout << "=== Payment Gateway Shutdown Complete ===" << std::endl;
    return 0;
}
