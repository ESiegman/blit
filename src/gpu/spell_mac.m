// Spelling on a Mac: the system's spell checker, in the languages given it. (The C++ side
// is spell.cpp; this is the part only Objective-C can say.)
#import <AppKit/AppKit.h>

#include <string.h>

static NSString* word_of(const char* s, size_t n) { return [[NSString alloc] initWithBytes:s length:n encoding:NSUTF8StringEncoding]; }

// Ready only when it finds a word that is not one: outside a login session
// (a launchd daemon's, as CI's own runner) it lists its languages but
// reaches no spell server, and passes every word.
int blit_spell_ready(void) {
    @autoreleasepool {
        NSSpellChecker* c = [NSSpellChecker sharedSpellChecker];
        if (!c || [[c availableLanguages] count] == 0) return 0;
        const NSRange r = [c checkSpellingOfString:@"qzxwvkj" startingAt:0 language:@"en" wrap:NO inSpellDocumentWithTag:0 wordCount:NULL];
        return r.location != NSNotFound;
    }
}

// Strings written into out (each ended by a 0), as many as fit, at most `most`; how many.
static int put_strings(NSArray<NSString*>* list, char* out, size_t room, int most) {
    int count = 0;
    size_t at = 0;
    for (NSString* x in list) {
        const char* u = [x UTF8String];
        const size_t len = strlen(u);
        if (at + len + 1 > room || count == most) break;
        memcpy(out + at, u, len + 1);
        at += len + 1;
        ++count;
    }
    return count;
}

// The languages it can check, by its own names: "en", "de", "pt_BR".
int blit_spell_languages(char* out, size_t room) {
    @autoreleasepool {
        return put_strings([[NSSpellChecker sharedSpellChecker] availableLanguages], out, room, 1000);
    }
}

int blit_spell_ok(const char* s, size_t n, const char* language) {
    @autoreleasepool {
        NSString* w = word_of(s, n);
        if (!w) return 1;
        const NSRange r = [[NSSpellChecker sharedSpellChecker] checkSpellingOfString:w startingAt:0 language:[NSString stringWithUTF8String:language] wrap:NO inSpellDocumentWithTag:0 wordCount:NULL];
        return r.location == NSNotFound;
    }
}

// Its guesses, as put_strings writes them; how many.
int blit_spell_suggest(const char* s, size_t n, const char* language, char* out, size_t room) {
    @autoreleasepool {
        NSString* w = word_of(s, n);
        if (!w) return 0;
        return put_strings([[NSSpellChecker sharedSpellChecker] guessesForWordRange:NSMakeRange(0, [w length]) inString:w language:[NSString stringWithUTF8String:language] inSpellDocumentWithTag:0], out, room, 12);
    }
}

void blit_spell_learn(const char* s, size_t n) {
    @autoreleasepool {
        NSString* w = word_of(s, n);
        if (w) [[NSSpellChecker sharedSpellChecker] learnWord:w];
    }
}
