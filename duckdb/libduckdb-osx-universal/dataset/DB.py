import os
import shutil
import kagglehub

# Local destination
local_dataset_path = "/Users/hadriensaigot/Desktop/2025-prj-hsaigot-reports/dataset"

# Make sure the folder exists
os.makedirs(local_dataset_path, exist_ok=True)

# Download Kaggle datasets
path1 = kagglehub.dataset_download("ahmedeldeghidy/bikescsv")
path2 = kagglehub.dataset_download("wardabilal/spotify-global-music-dataset-20092025")

print("Downloaded paths:")
print("Bike dataset:", path1)
print("Spotify dataset:", path2)

# Copy contents to your dataset folder
def copy_to_local(src_path):
    if os.path.isdir(src_path):
        for file in os.listdir(src_path):
            full_src = os.path.join(src_path, file)
            full_dst = os.path.join(local_dataset_path, file)
            shutil.copy(full_src, full_dst)
    else:
        shutil.copy(src_path, local_dataset_path)

copy_to_local(path1)
copy_to_local(path2)

print("Files copied to:", local_dataset_path)
