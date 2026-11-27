// Host tests for the relay/device wire protocol (main/agent_proto.c).
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "agent_proto.h"

static bool parse(const char *line, am_msg_t *msg)
{
    return am_parse_line(line, strlen(line), msg);
}

static void test_simple_messages(void)
{
    am_msg_t msg;

    assert(parse("H", &msg) && msg.type == AM_MSG_HEARTBEAT);
    assert(parse("X", &msg) && msg.type == AM_MSG_RESET);
    assert(parse("C\tab12", &msg) && msg.type == AM_MSG_CANCEL);
    assert(strcmp(msg.id, "ab12") == 0);

    // Trailing fields, unknown types and empty input are all rejected.
    assert(!parse("H\textra", &msg) && msg.type == AM_MSG_INVALID);
    assert(!parse("Z", &msg));
    assert(!parse("", &msg));
    assert(!parse("HH", &msg));
    assert(!am_parse_line(NULL, 0, &msg));
}

static void test_session(void)
{
    am_msg_t msg;

    assert(parse("S\t3\tW\tai-passport\tBash: idf.py build", &msg));
    assert(msg.type == AM_MSG_SESSION && msg.slot == 3 && msg.state == AM_SESSION_WORKING);
    assert(strcmp(msg.name, "ai-passport") == 0);
    assert(strcmp(msg.detail, "Bash: idf.py build") == 0);

    assert(parse("S\t0\tA\tx\t", &msg) && msg.state == AM_SESSION_ATTENTION);
    assert(msg.detail[0] == '\0');
    assert(parse("S\t5\tI\tx\ty", &msg) && msg.state == AM_SESSION_IDLE);
    assert(parse("S\t0\tE\t\t", &msg) && msg.state == AM_SESSION_ENDED);

    assert(!parse("S\t6\tW\tx\ty", &msg));   // slot out of range
    assert(!parse("S\t12\tW\tx\ty", &msg));
    assert(!parse("S\t0\tQ\tx\ty", &msg));   // unknown state
    assert(!parse("S\t0\tW\tx", &msg));      // missing detail
}

static void test_prompt(void)
{
    am_msg_t msg;

    // The detail is the last field, so a tab inside it stays part of it.
    assert(parse("P\tk9Z\t2\tBash\trm -rf build\tnow", &msg));
    assert(msg.type == AM_MSG_PROMPT && msg.slot == 2);
    assert(strcmp(msg.id, "k9Z") == 0);
    assert(strcmp(msg.name, "Bash") == 0);
    assert(strcmp(msg.detail, "rm -rf build?now") == 0);

    assert(!parse("P\t\t2\tBash\tx", &msg));            // empty id
    assert(!parse("P\ta-b\t2\tBash\tx", &msg));         // id must be alphanumeric
    assert(!parse("P\t0123456789\t2\tBash\tx", &msg));  // id too long
    assert(!parse("P\tab\t9\tBash\tx", &msg));          // bad slot
}

static void test_detail_messages(void)
{
    am_msg_t msg;
    char out[AM_TX_MAX];

    assert(parse("B\t4", &msg) && msg.type == AM_MSG_DETAIL_BEGIN && msg.slot == 4);
    assert(parse("F\t0", &msg) && msg.type == AM_MSG_DETAIL_END && msg.slot == 0);
    assert(parse("T\t2\tP\tfix the login bug", &msg));
    assert(msg.type == AM_MSG_DETAIL_ITEM && msg.slot == 2 && msg.kind == AM_ITEM_PROMPT);
    assert(strcmp(msg.detail, "fix the login bug") == 0);
    assert(parse("T\t2\tH\t", &msg) && msg.kind == AM_ITEM_RECENT && msg.detail[0] == '\0');

    assert(!parse("B", &msg));
    assert(!parse("B\t6", &msg));
    assert(!parse("F\t0\textra", &msg));
    assert(!parse("T\t2\tZ\ttext", &msg));     // unknown kind
    assert(!parse("T\t2\tPP\ttext", &msg));
    assert(!parse("T\t2\tP", &msg));           // missing text
    assert(!parse("T\t2\tP\ta\tb", &msg));     // text may not contain a tab

    assert(am_format_detail_request(out, sizeof(out), 3) == 4 && strcmp(out, "Q\t3\n") == 0);
    assert(am_format_detail_request(out, sizeof(out), -1) == 4 && strcmp(out, "Q\t-\n") == 0);
    assert(am_format_detail_request(out, sizeof(out), AM_SLOT_COUNT) == 0);
    assert(am_format_detail_request(out, 4, 0) == 0);
}

static void test_text_is_truncated_and_sanitised(void)
{
    am_msg_t msg;
    char line[AM_LINE_MAX + 1];

    memset(line, 'n', sizeof(line));
    memcpy(line, "S\t1\tW\t", 6);
    line[60] = '\t';
    line[AM_LINE_MAX] = '\0';
    assert(parse(line, &msg));
    assert(strlen(msg.name) == AM_NAME_MAX - 1);
    assert(strlen(msg.detail) == AM_DETAIL_MAX - 1);

    // UTF-8 passes through; control bytes do not.
    assert(parse("S\t1\tW\tcaf\xc3\xa9\tbell\x07", &msg));
    assert(strcmp(msg.name, "caf\xc3\xa9") == 0);
    assert(strcmp(msg.detail, "bell?") == 0);

    // Vietnamese: two- and three-byte letters survive intact.
    assert(parse("S\t1\tW\tx\tSửa lỗi đăng nhập", &msg));
    assert(strcmp(msg.detail, "Sửa lỗi đăng nhập") == 0);

    // Malformed input never reaches the renderer: a stray continuation byte, a
    // cut-off sequence, an overlong form, a surrogate, and a byte past U+10FFFF.
    assert(parse("S\t1\tW\tx\ta\x80z", &msg) && strcmp(msg.detail, "a?z") == 0);
    assert(parse("S\t1\tW\tx\ta\xe1\xbb", &msg) && strcmp(msg.detail, "a??") == 0);
    assert(parse("S\t1\tW\tx\t\xc0\xaf", &msg) && strcmp(msg.detail, "??") == 0);
    assert(parse("S\t1\tW\tx\t\xed\xa0\x80", &msg) && strcmp(msg.detail, "???") == 0);
    assert(parse("S\t1\tW\tx\t\xf5\x80", &msg) && strcmp(msg.detail, "??") == 0);
    assert(parse("S\t1\tW\tx\t\xf0\x9f\x98\x80", &msg) && strlen(msg.detail) == 4);

    // Truncation falls between characters: 19 bytes hold nine two-byte letters
    // and one more byte, which is not enough for a tenth.
    assert(parse("S\t1\tW\t"
                 "\xc4\x91\xc4\x91\xc4\x91\xc4\x91\xc4\x91\xc4\x91\xc4\x91\xc4\x91\xc4\x91\xc4\x91\xc4\x91"
                 "\t", &msg));
    assert(strlen(msg.name) == 18);
    assert((unsigned char)msg.name[16] == 0xc4 && (unsigned char)msg.name[17] == 0x91);

    // Longer than a line can ever be.
    assert(!am_parse_line(line, AM_LINE_MAX + 1, &msg));
}

static void test_format_decision(void)
{
    char out[AM_TX_MAX];

    assert(am_format_decision(out, sizeof(out), "ab12", AM_DECISION_ALLOW) == 9);
    assert(strcmp(out, "D\tab12\tA\n") == 0);
    assert(am_format_decision(out, sizeof(out), "ab12", AM_DECISION_DENY) == 9);
    assert(strcmp(out, "D\tab12\tN\n") == 0);
    assert(am_format_decision(out, sizeof(out), "z", AM_DECISION_SKIP) == 6);
    assert(strcmp(out, "D\tz\tS\n") == 0);

    // The longest legal id still fits the transmit buffer.
    assert(am_format_decision(out, sizeof(out), "123456789", AM_DECISION_ALLOW) == 14);

    assert(am_format_decision(out, sizeof(out), "", AM_DECISION_ALLOW) == 0);
    assert(am_format_decision(out, 8, "ab12", AM_DECISION_ALLOW) == 0);
    assert(am_format_decision(out, sizeof(out), "0123456789", AM_DECISION_ALLOW) == 0);
    assert(am_format_decision(out, sizeof(out), "ab12", (am_decision_t)7) == 0);
}

static char s_lines[4][AM_LINE_MAX + 1];
static int s_line_count;

static void collect(const char *line, size_t len, void *ctx)
{
    (void)ctx;
    assert(s_line_count < 4);
    assert(strlen(line) == len);
    strcpy(s_lines[s_line_count++], line);
}

static void feed(am_line_buf_t *lb, const char *text)
{
    am_line_feed(lb, (const uint8_t *)text, strlen(text), collect, NULL);
}

static void test_line_assembly(void)
{
    am_line_buf_t lb;
    char big[AM_LINE_MAX + 20];

    am_line_reset(&lb);

    // Split across writes, joined in one write, with CRLF and blank lines.
    s_line_count = 0;
    feed(&lb, "H\nS\t0\tW\tna");
    assert(s_line_count == 1 && strcmp(s_lines[0], "H") == 0);
    feed(&lb, "me\tdetail\r\n\nX\n");
    assert(s_line_count == 3);
    assert(strcmp(s_lines[1], "S\t0\tW\tname\tdetail") == 0);
    assert(strcmp(s_lines[2], "X") == 0);

    // An over-long line is dropped whole and the stream recovers after it.
    s_line_count = 0;
    memset(big, 'a', sizeof(big) - 1);
    big[sizeof(big) - 1] = '\0';
    feed(&lb, big);
    feed(&lb, "tail\nH\n");
    assert(s_line_count == 1 && strcmp(s_lines[0], "H") == 0);

    // Exactly the maximum length is still delivered.
    s_line_count = 0;
    big[AM_LINE_MAX] = '\0';
    feed(&lb, big);
    feed(&lb, "\n");
    assert(s_line_count == 1 && strlen(s_lines[0]) == AM_LINE_MAX);

    // A reset (disconnect) discards a half-received line.
    s_line_count = 0;
    feed(&lb, "S\t0\tW");
    am_line_reset(&lb);
    feed(&lb, "H\n");
    assert(s_line_count == 1 && strcmp(s_lines[0], "H") == 0);
}

int main(void)
{
    test_simple_messages();
    test_session();
    test_prompt();
    test_detail_messages();
    test_text_is_truncated_and_sanitised();
    test_format_decision();
    test_line_assembly();
    printf("test_agent_proto: PASS\n");
    return 0;
}
