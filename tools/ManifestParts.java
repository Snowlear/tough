// The manifest parts of Google's libraries (engine/android/SET.xml) and of the ad networks a game asked for
// (engine/android/ads/NAME.xml) as one part, for build_android.sh:
//     java tools/ManifestParts.java OUT.xml PART.xml ...
// Each part is what tools/play_libs.py writes: the elements for <manifest>, the line <!-- application -->, the
// elements for <application>. They are joined the way play_libs.py joins the libraries' own manifests: the same
// element (its tag and android:name) from two parts is one, its children joined, the first one's attributes
// first; every <queries> is one. Run by the JDK as it is (no class files): only when a game has ad networks.
import java.io.StringReader;
import java.io.StringWriter;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import javax.xml.parsers.DocumentBuilder;
import javax.xml.parsers.DocumentBuilderFactory;
import javax.xml.transform.OutputKeys;
import javax.xml.transform.Transformer;
import javax.xml.transform.TransformerFactory;
import javax.xml.transform.dom.DOMSource;
import javax.xml.transform.stream.StreamResult;
import org.w3c.dom.Document;
import org.w3c.dom.Element;
import org.w3c.dom.NamedNodeMap;
import org.w3c.dom.Node;
import org.xml.sax.InputSource;

public class ManifestParts {
    static final String A = "http://schemas.android.com/apk/res/android";
    static final String MARK = "<!-- application -->";
    static DocumentBuilder parser;
    static Transformer out;

    public static void main(String[] args) throws Exception {
        DocumentBuilderFactory f = DocumentBuilderFactory.newInstance();
        f.setNamespaceAware(true);
        parser = f.newDocumentBuilder();
        out = TransformerFactory.newInstance().newTransformer();
        out.setOutputProperty(OutputKeys.OMIT_XML_DECLARATION, "yes");
        Map<String, Element> top = new LinkedHashMap<>(), app = new LinkedHashMap<>();
        StringBuilder names = new StringBuilder();
        for (int i = 1; i < args.length; i++) {
            String text = new String(Files.readAllBytes(Path.of(args[i])), StandardCharsets.UTF_8).replace("\r", "");
            int at = text.indexOf("\n" + MARK + "\n");
            if (at < 0) throw new IllegalArgumentException(args[i] + ": no " + MARK + " line");
            add(top, text.substring(0, at));
            add(app, text.substring(at + MARK.length() + 2));
            names.append(names.length() > 0 ? ", " : "").append(Path.of(args[i]).getFileName());
        }
        String whole = "<!-- The manifest parts " + names + " as one: written by build_android.sh (tools/ManifestParts.java). -->\n"
            + text(top) + MARK + "\n" + text(app);
        Files.write(Path.of(args[0]), whole.getBytes(StandardCharsets.UTF_8));
    }

    /** The elements of one part's half, each joined into the ones with its key. */
    static void add(Map<String, Element> into, String half) throws Exception {
        Document d = parser.parse(new InputSource(new StringReader(
            "<r xmlns:android=\"" + A + "\">" + half.replaceAll("(?s)<!--.*?-->", "") + "</r>")));
        for (Node n = d.getDocumentElement().getFirstChild(); n != null; n = n.getNextSibling()) {
            if (!(n instanceof Element)) continue;
            Element e = (Element) n;
            String k = key(e);
            Element have = into.get(k);
            if (have == null) into.put(k, e);
            else join(have, e);
        }
    }

    static String key(Element e) throws Exception {
        if (e.getTagName().equals("queries")) return "queries";
        String name = e.getAttributeNS(A, "name");
        return e.getTagName() + " " + (name.isEmpty() ? show(e) : name);
    }

    /** e's attributes that into lacks, and e's children that into has no child with the same key of. */
    static void join(Element into, Element e) throws Exception {
        NamedNodeMap at = e.getAttributes();
        for (int i = 0; i < at.getLength(); i++) {
            Node a = at.item(i);
            if (a.getNamespaceURI() != null && !into.hasAttributeNS(a.getNamespaceURI(), a.getLocalName()))
                into.setAttributeNS(a.getNamespaceURI(), a.getNodeName(), a.getNodeValue());
            else if (a.getNamespaceURI() == null && !into.hasAttribute(a.getNodeName()))
                into.setAttribute(a.getNodeName(), a.getNodeValue());
        }
        List<String> have = new ArrayList<>();
        for (Node c = into.getFirstChild(); c != null; c = c.getNextSibling())
            if (c instanceof Element) have.add(key((Element) c));
        for (Node c = e.getFirstChild(); c != null; c = c.getNextSibling())
            if (c instanceof Element && !have.contains(key((Element) c)))
                into.appendChild(into.getOwnerDocument().importNode(c, true));
    }

    static String show(Node n) throws Exception {
        StringWriter w = new StringWriter();
        out.transform(new DOMSource(n), new StreamResult(w));
        return w.toString().replace(" xmlns:android=\"" + A + "\"", "");
    }

    static String text(Map<String, Element> items) throws Exception {
        StringBuilder b = new StringBuilder();
        for (Element e : items.values()) b.append("    ").append(show(e).replaceAll("\n\\s*\n", "\n")).append('\n');
        return b.toString();
    }
}
