// Opt-in macOS transport: compile this unit, link Foundation.

#include "telemetry_transport.h"

#ifndef __APPLE__
#error "telemetry_native_macos.mm is the macOS unit; compile the Windows or unsupported unit instead"
#endif

#import <Foundation/Foundation.h>
#include <dispatch/dispatch.h>

@interface AfterhoursTelemetrySessionDelegate
    : NSObject <NSURLSessionTaskDelegate>
@end

@implementation AfterhoursTelemetrySessionDelegate
// No redirects: one could walk https down to http or another host.
- (void)URLSession:(NSURLSession *)session
                   task:(NSURLSessionTask *)task
    willPerformHTTPRedirection:(NSHTTPURLResponse *)response
                    newRequest:(NSURLRequest *)request
             completionHandler:
                 (void (^)(NSURLRequest *_Nullable))completionHandler {
  (void)session;
  (void)task;
  (void)response;
  (void)request;
  completionHandler(nil);
}
@end

namespace afterhours {
namespace {

struct NSURLSessionTelemetryTransport : TelemetryTransport {
  TelemetryPostResult post(const std::string &endpoint,
                           const std::string &body,
                           const std::string &content_type,
                           int timeout_ms) override {
    if (!telemetry_endpoint_usable(endpoint))
      return TelemetryPostResult::permanent();
    @autoreleasepool {
      NSString *url_text = [NSString stringWithUTF8String:endpoint.c_str()];
      NSURL *url = url_text ? [NSURL URLWithString:url_text] : nil;
      if (!url || ![url host]) return TelemetryPostResult::permanent();

      NSMutableURLRequest *request = [NSMutableURLRequest requestWithURL:url];
      [request setHTTPMethod:@"POST"];
      [request setHTTPBody:[NSData dataWithBytes:body.data()
                                          length:body.size()]];
      NSString *type = [NSString stringWithUTF8String:content_type.c_str()];
      if (type) [request setValue:type forHTTPHeaderField:@"Content-Type"];
      [request setValue:@"afterhours-telemetry/1"
          forHTTPHeaderField:@"User-Agent"];
      const NSTimeInterval seconds =
          timeout_ms > 0 ? timeout_ms / 1000.0 : 4.0;
      [request setTimeoutInterval:seconds];

      // Ephemeral: no cookies, no cache.
      NSURLSessionConfiguration *config =
          [NSURLSessionConfiguration ephemeralSessionConfiguration];
      [config setHTTPCookieAcceptPolicy:NSHTTPCookieAcceptPolicyNever];
      [config setHTTPCookieStorage:nil];
      [config setURLCache:nil];
      [config setRequestCachePolicy:NSURLRequestReloadIgnoringLocalCacheData];
      [config setTimeoutIntervalForRequest:seconds];
      [config setTimeoutIntervalForResource:seconds];

      AfterhoursTelemetrySessionDelegate *delegate =
          [[AfterhoursTelemetrySessionDelegate alloc] init];
      NSURLSession *session = [NSURLSession sessionWithConfiguration:config
                                                            delegate:delegate
                                                       delegateQueue:nil];
      [delegate release];

      // Shared: a late completion still writes somewhere.
      struct Completion {
        TelemetryPostResult result = TelemetryPostResult::retryable();
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        ~Completion() { dispatch_release(done); }
      };
      auto completion = std::make_shared<Completion>();
      NSURLSessionDataTask *task = [session
          dataTaskWithRequest:request
            completionHandler:^(NSData *data, NSURLResponse *response,
                                NSError *error) {
              (void)data;
              if (!error && [response isKindOfClass:[NSHTTPURLResponse class]]) {
                NSHTTPURLResponse *http = (NSHTTPURLResponse *)response;
                NSString *retry =
                    [http valueForHTTPHeaderField:@"Retry-After"];
                const char *retry_text = retry ? [retry UTF8String] : "";
                completion->result = telemetry_result_for_status(
                    static_cast<int>([http statusCode]),
                    telemetry_retry_after_ms(retry_text ? retry_text : ""));
              }
              dispatch_semaphore_signal(completion->done);
            }];
      [task resume];
      // Just past the request timeout, so a wedged session can't hang us.
      const dispatch_time_t deadline = dispatch_time(
          DISPATCH_TIME_NOW,
          static_cast<int64_t>((seconds + 1.0) * NSEC_PER_SEC));
      TelemetryPostResult result = TelemetryPostResult::retryable();
      if (dispatch_semaphore_wait(completion->done, deadline) == 0)
        result = completion->result;
      else
        [task cancel];
      [session invalidateAndCancel];
      return result;
    }
  }

  std::string_view name() const override { return "nsurlsession"; }
};

}  // namespace

std::unique_ptr<TelemetryTransport> make_native_telemetry_transport() {
  return std::make_unique<NSURLSessionTelemetryTransport>();
}

}  // namespace afterhours
