// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
#include "web_fetch.h"

#import <Foundation/Foundation.h>

namespace {

// SpongeBob Game Station's servers. Nothing else: the games' ad and tracking addresses are left unanswered.
BOOL Allowed(NSURL* url) {
  NSString* scheme = url.scheme.lowercaseString;
  if (!([scheme isEqualToString:@"http"] || [scheme isEqualToString:@"https"])) return NO;
  NSString* host = url.host.lowercaseString;
  for (NSString* domain in @[ @"bluearkspongebob.com", @"spongebobgs.com" ]) {
    if ([host isEqualToString:domain] || [host hasSuffix:[@"." stringByAppendingString:domain]]) return YES;
  }
  return NO;
}

}  // namespace

// A redirect must not lead a game somewhere the list does not allow.
@interface RBGameServerRedirects : NSObject <NSURLSessionTaskDelegate>
@end
@implementation RBGameServerRedirects
- (void)URLSession:(NSURLSession*)session
                          task:(NSURLSessionTask*)task
    willPerformHTTPRedirection:(NSHTTPURLResponse*)response
                    newRequest:(NSURLRequest*)request
             completionHandler:(void (^)(NSURLRequest*))completionHandler {
  completionHandler(Allowed(request.URL) ? request : nil);
}
@end

namespace rb::platform::ios {

bool FetchGameServer(const std::string& url, const std::vector<std::uint8_t>& post,
                     std::function<void(WebReply)> done) {
  @autoreleasepool {
    NSString* text = [NSString stringWithUTF8String:url.c_str()];
    NSURL* address = text ? [NSURL URLWithString:text] : nil;
    if (!address || !Allowed(address)) return false;
    NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:address];
    request.timeoutInterval = 20;
    if (!post.empty()) {
      request.HTTPMethod = @"POST";
      request.HTTPBody = [NSData dataWithBytes:post.data() length:post.size()];
      [request setValue:@"application/x-www-form-urlencoded" forHTTPHeaderField:@"Content-Type"];
    }
    static NSURLSession* session =
        [NSURLSession sessionWithConfiguration:NSURLSessionConfiguration.ephemeralSessionConfiguration
                                      delegate:[[RBGameServerRedirects alloc] init]
                                 delegateQueue:nil];
    [[session dataTaskWithRequest:request
                completionHandler:^(NSData* data, NSURLResponse* response, NSError* error) {
                  WebReply reply;
                  if (error || ![response isKindOfClass:NSHTTPURLResponse.class]) {
                    reply.error = error ? error.localizedDescription.UTF8String : "no HTTP response";
                  } else {
                    NSHTTPURLResponse* http = static_cast<NSHTTPURLResponse*>(response);
                    reply.status = static_cast<int>(http.statusCode);
                    if (http.MIMEType) reply.content_type = http.MIMEType.UTF8String;
                    const auto* bytes = static_cast<const std::uint8_t*>(data.bytes);
                    reply.body.assign(bytes, bytes + data.length);
                  }
                  done(std::move(reply));
                }] resume];
    return true;
  }
}

}  // namespace rb::platform::ios
