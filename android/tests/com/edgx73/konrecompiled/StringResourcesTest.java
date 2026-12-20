package com.edgx73.konrecompiled;

import java.nio.file.Path;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.TreeSet;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

import javax.xml.parsers.DocumentBuilderFactory;

import org.w3c.dom.Element;
import org.w3c.dom.Node;
import org.w3c.dom.NodeList;

/** Checks that both Android string tables have the same keys and format markers. */
public final class StringResourcesTest {
    private static final Pattern FORMAT =
            Pattern.compile("%(?:\\d+\\$)?[-#+ 0,(]*\\d*(?:\\.\\d+)?[a-zA-Z%]");

    private static void check(boolean condition, String message) {
        if (!condition) {
            throw new AssertionError(message);
        }
    }

    private static Map<String, String> read(Path file) throws Exception {
        final DocumentBuilderFactory factory = DocumentBuilderFactory.newInstance();
        final org.w3c.dom.Document document = factory.newDocumentBuilder().parse(file.toFile());
        final Map<String, String> values = new LinkedHashMap<>();
        final NodeList nodes = document.getDocumentElement().getChildNodes();
        for (int i = 0; i < nodes.getLength(); i++) {
            final Node node = nodes.item(i);
            if (node.getNodeType() != Node.ELEMENT_NODE) {
                continue;
            }
            final Element element = (Element) node;
            if (!"string".equals(element.getTagName())) {
                continue;
            }
            final String name = element.getAttribute("name");
            check(!name.isEmpty(), "string without a name in " + file);
            check(!values.containsKey(name), "duplicate string name " + name + " in " + file);
            values.put(name, element.getTextContent());
        }
        return values;
    }

    private static List<String> markers(String value) {
        final List<String> found = new ArrayList<>();
        final Matcher matcher = FORMAT.matcher(value);
        while (matcher.find()) {
            found.add(matcher.group());
        }
        return found;
    }

    public static void main(String[] args) throws Exception {
        final Path base = Path.of(args.length > 0 ? args[0] : "android/app/res");
        final Map<String, String> english = read(base.resolve("values/strings.xml"));
        final Map<String, String> spanish = read(base.resolve("values-es/strings.xml"));

        check(english.keySet().equals(spanish.keySet()),
                "key sets differ: default=" + new TreeSet<>(english.keySet())
                        + " es=" + new TreeSet<>(spanish.keySet()));
        for (Map.Entry<String, String> entry : english.entrySet()) {
            final String key = entry.getKey();
            final List<String> enMarkers = markers(entry.getValue());
            final List<String> esMarkers = markers(spanish.get(key));
            check(enMarkers.equals(esMarkers),
                    "format markers differ for " + key + ": " + enMarkers + " vs " + esMarkers);
        }
        check(!spanish.get("controls_help").contains("botón ?"),
                "Spanish controls_help still mentions the ? button");
        check(!english.get("controls_help").contains("? button"),
                "English controls_help still mentions the ? button");
        System.out.println("PASS StringResources: " + english.size()
                + " keys, same keys and format markers in default and es");
    }
}
