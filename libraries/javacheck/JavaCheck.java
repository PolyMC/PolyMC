public final class JavaCheck {

    private static final String[] CHECKED_PROPERTIES = new String[] {
            "os.arch",
            "java.version",
            "java.vendor"
    };

    private static final String[] OPTIONAL_PROPERTIES = new String[] {
            "sun.arch.data.model"
    };

    public static void main(String[] args) {
        int returnCode = 0;

        for (String key : CHECKED_PROPERTIES) {
            String property = System.getProperty(key);

            if (property != null) {
                System.out.println(key + "=" + property);
            } else {
                returnCode = 1;
            }
        }

        for (String key : OPTIONAL_PROPERTIES) {
            String property = System.getProperty(key);

            if (property != null) {
                System.out.println(key + "=" + property);
            }
        }

        System.exit(returnCode);
    }

}
