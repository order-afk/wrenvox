package android.content.res;

/** Stands in for the one of Android: the assets are the files of a folder. src/test/cpp/fake_android.cpp reads them. */
public final class AssetManager {
    public final byte[] folder;

    public AssetManager(byte[] folder) {
        this.folder = folder;
    }
}
