"""Shared test data (real Telethon objects) for the oracle (the Python app code) and the mock Telegram server."""
import datetime
from telethon.tl import types as T

UTC = datetime.timezone.utc
DATE = datetime.datetime(2026, 12, 1, 12, 0, tzinfo=UTC)

def audio(mid, did, perf, title, fname, size, dur=125, text="", peer=1):
    attrs = [T.DocumentAttributeAudio(duration=dur, title=title or None, performer=perf or None)]
    if fname:
        attrs.append(T.DocumentAttributeFilename(fname))
    doc = T.Document(id=did, access_hash=did * 7 + 1, file_reference=b"ref%d" % did + b"x" * 30, date=DATE, mime_type="audio/mpeg", size=size,
                     dc_id=4, attributes=attrs, thumbs=[T.PhotoStrippedSize("i", b"\x01\x28\x28\xff")])
    m = T.Message(id=mid, peer_id=T.PeerChannel(peer), date=DATE, message=text, media=T.MessageMediaDocument(document=doc),
                  entities=[T.MessageEntityBold(0, 2)] if text else None, views=100, forwards=2)
    m._text = text
    return m

def photo(mid, pid, text="", peer=1):
    ph = T.Photo(id=pid, access_hash=pid * 3, file_reference=b"pref%d" % pid, date=DATE, sizes=[T.PhotoSize("m", 320, 240, 12345), T.PhotoStrippedSize("i", b"\x01\x02\x03")], dc_id=2)
    m = T.Message(id=mid, peer_id=T.PeerChannel(peer), date=DATE, message=text, media=T.MessageMediaPhoto(photo=ph))
    m._text = text
    return m

def text_msg(mid, text, peer=1):
    m = T.Message(id=mid, peer_id=T.PeerChannel(peer), date=DATE, message=text)
    m._text = text
    return m

def webpage_msg(mid, text, peer=1):
    wp = T.WebPage(id=9000 + mid, url="https://x.y/z", display_url="x.y/z", hash=0, document=T.Document(id=777000 + mid, access_hash=1, file_reference=b"w", date=DATE, mime_type="application/pdf", size=5, dc_id=1, attributes=[T.DocumentAttributeFilename("inner.pdf")]))
    m = T.Message(id=mid, peer_id=T.PeerChannel(peer), date=DATE, message=text, media=T.MessageMediaWebPage(webpage=wp))
    m._text = text
    return m

def service(mid, peer=1):
    return T.MessageService(id=mid, peer_id=T.PeerChannel(peer), date=DATE, action=T.MessageActionPinMessage())

def reply_with_media(mid, did, peer=1):
    """reply to a message whose media is a document: the inner doc must NOT be captured as this message's media."""
    inner = T.Document(id=555000 + did, access_hash=5, file_reference=b"in", date=DATE, mime_type="audio/mpeg", size=9, dc_id=1,
                       attributes=[T.DocumentAttributeAudio(duration=3, title="ReplyInner", performer="R")])
    rh = T.MessageReplyHeader(reply_to_msg_id=3, reply_media=T.MessageMediaDocument(document=inner))
    m = T.Message(id=mid, peer_id=T.PeerChannel(peer), date=DATE, message="just a reply", reply_to=rh)
    m._text = "just a reply"
    return m

# ids: source1 = channel 101 ; source2 = channel 102 ; dest = channel 900
def build():
    MB = 1048576
    dest = [  # newest first
        text_msg(50, "hello"),
        audio(49, 3001, "Old Artist", "Old Song", "old.mp3", 3 * MB, text="● 35948\n\n   | Band: Old Artist\n   | Title: Old Song"),
        audio(48, 3002, "Dup Artist", "Dup Song", "dup.mp3", 4 * MB, text="● 35947"),
        audio(47, 3003, "", "", "Some - Thing.mp3", 2 * MB, text="● 35946"),
    ]
    src1 = [  # newest first
        service(300),
        audio(299, 4001, "New Artist", "Fresh Song", "fresh.mp3", 5 * MB),                     # new, full tags
        audio(298, 3002, "Dup Artist", "Dup Song", "dup.mp3", 4 * MB),                          # same doc id as dest → skip
        audio(297, 4002, "dup artist", "DUP  song!", "other.mp3", 4 * MB),                      # same song (norm) with different file → skip via n: key
        audio(296, 4003, "", "", "Artist X - Track Y.mp3", 3 * MB, dur=61),                      # no tags: filename fallback
        photo(295, 6001, "pic"),                                                                # skipped (audio only)
        reply_with_media(294, 8),                                                               # text; ignored
        audio(293, 4004, "مهسا", "آهنگ نو", "", 2 * MB, dur=200),   # Persian tags, no filename
    ]
    src2 = [
        audio(199, 4005, "Second", "Source Song", "s.mp3", 6 * MB),
        audio(198, 4001, "New Artist", "Fresh Song", "fresh.mp3", 5 * MB),                      # duplicate of src1's (same doc id) → skip within run
        webpage_msg(197, "link https://x.y/z"),
        audio(196, 4006, "Third", "Over Cap", "c.mp3", 1 * MB),
    ]
    return {101: src1, 102: src2, 900: dest}
