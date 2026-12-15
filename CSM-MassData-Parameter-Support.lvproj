<?xml version='1.0' encoding='UTF-8'?>
<Project Type="Project" LVVersion="17008000">
	<Property Name="CCSymbols" Type="Str"></Property>
	<Property Name="NI.LV.All.SaveVersion" Type="Str">17.0</Property>
	<Property Name="NI.LV.All.SourceOnly" Type="Bool">true</Property>
	<Property Name="NI.Project.Description" Type="Str"></Property>
	<Property Name="SMProvider.SMVersion" Type="Int">201310</Property>
	<Item Name="My Computer" Type="My Computer">
		<Property Name="IOScan.Faults" Type="Str"></Property>
		<Property Name="IOScan.NetVarPeriod" Type="UInt">100</Property>
		<Property Name="IOScan.NetWatchdogEnabled" Type="Bool">false</Property>
		<Property Name="IOScan.Period" Type="UInt">10000</Property>
		<Property Name="IOScan.PowerupMode" Type="UInt">0</Property>
		<Property Name="IOScan.Priority" Type="UInt">9</Property>
		<Property Name="IOScan.ReportModeConflict" Type="Bool">true</Property>
		<Property Name="IOScan.StartEngineOnDeploy" Type="Bool">false</Property>
		<Property Name="server.app.propertiesEnabled" Type="Bool">true</Property>
		<Property Name="server.control.propertiesEnabled" Type="Bool">true</Property>
		<Property Name="server.tcp.enabled" Type="Bool">false</Property>
		<Property Name="server.tcp.port" Type="Int">0</Property>
		<Property Name="server.tcp.serviceName" Type="Str">My Computer/VI Server</Property>
		<Property Name="server.tcp.serviceName.default" Type="Str">My Computer/VI Server</Property>
		<Property Name="server.vi.callsEnabled" Type="Bool">true</Property>
		<Property Name="server.vi.propertiesEnabled" Type="Bool">true</Property>
		<Property Name="specify.custom.address" Type="Bool">false</Property>
		<Item Name="addons" Type="Folder" URL="../addons">
			<Property Name="NI.DISK" Type="Bool">true</Property>
		</Item>
		<Item Name="Arguments" Type="Folder" URL="../Arguments">
			<Property Name="NI.DISK" Type="Bool">true</Property>
		</Item>
		<Item Name="core" Type="Folder" URL="../core">
			<Property Name="NI.DISK" Type="Bool">true</Property>
		</Item>
		<Item Name="CSM Tool" Type="Folder" URL="../CSM Tool">
			<Property Name="NI.DISK" Type="Bool">true</Property>
		</Item>
		<Item Name="example" Type="Folder" URL="../example">
			<Property Name="NI.DISK" Type="Bool">true</Property>
		</Item>
		<Item Name="help" Type="Folder" URL="../help">
			<Property Name="NI.DISK" Type="Bool">true</Property>
		</Item>
		<Item Name="CSM MassData Status Message.vi" Type="VI" URL="../.tmp/CSM MassData Status Message.vi"/>
		<Item Name="CSM-MassData-Parameter-Support.vipb" Type="Document" URL="../CSM-MassData-Parameter-Support.vipb"/>
		<Item Name="lvai_exec_state.vi" Type="VI" URL="/C/Users/yaoli.NI/AppData/Local/Temp/LabVIEWMCP/helpers/lvai_exec_state.vi"/>
		<Item Name="lvai_run_and_read_typed.vi" Type="VI" URL="/C/Users/yaoli.NI/AppData/Local/Temp/LabVIEWMCP/helpers/lvai_run_and_read_typed.vi"/>
		<Item Name="lvpane_probe.vi" Type="VI" URL="/C/Users/yaoli.NI/AppData/Local/Temp/LabVIEWMCP/helpers/lvpane_probe.vi"/>
		<Item Name="Dependencies" Type="Dependencies"/>
		<Item Name="Build Specifications" Type="Build">
			<Item Name="massdataInlvlibp.lvlibp" Type="Packed Library">
				<Property Name="Bld_autoIncrement" Type="Bool">true</Property>
				<Property Name="Bld_buildCacheID" Type="Str">{D1C9083B-6DEA-42A7-B631-C294C8861819}</Property>
				<Property Name="Bld_buildSpecName" Type="Str">massdataInlvlibp.lvlibp</Property>
				<Property Name="Bld_excludeLibraryItems" Type="Bool">true</Property>
				<Property Name="Bld_excludePolymorphicVIs" Type="Bool">true</Property>
				<Property Name="Bld_localDestDir" Type="Path">../builds/NI_AB_PROJECTNAME/massdataInlvlibp.lvlibp</Property>
				<Property Name="Bld_localDestDirType" Type="Str">relativeToCommon</Property>
				<Property Name="Bld_modifyLibraryFile" Type="Bool">true</Property>
				<Property Name="Bld_previewCacheID" Type="Str">{BF7D7223-BF19-435F-ACCA-33664DA84ED8}</Property>
				<Property Name="Bld_version.build" Type="Int">1</Property>
				<Property Name="Bld_version.major" Type="Int">1</Property>
				<Property Name="Destination[0].destName" Type="Str">massdataInlvlibp.lvlibp</Property>
				<Property Name="Destination[0].path" Type="Path">../builds/NI_AB_PROJECTNAME/massdataInlvlibp.lvlibp/massdataInlvlibp.lvlibp</Property>
				<Property Name="Destination[0].preserveHierarchy" Type="Bool">true</Property>
				<Property Name="Destination[0].type" Type="Str">App</Property>
				<Property Name="Destination[1].destName" Type="Str">Support Directory</Property>
				<Property Name="Destination[1].path" Type="Path">../builds/NI_AB_PROJECTNAME/massdataInlvlibp.lvlibp</Property>
				<Property Name="DestinationCount" Type="Int">2</Property>
				<Property Name="PackedLib_callersAdapt" Type="Bool">true</Property>
				<Property Name="Source[0].itemID" Type="Str">{32CF3382-7B44-4EF8-818B-A06E7E5E390B}</Property>
				<Property Name="Source[0].type" Type="Str">Container</Property>
				<Property Name="Source[1].destinationIndex" Type="Int">0</Property>
				<Property Name="Source[1].itemID" Type="Ref">/My Computer/_test/massdataInlvlibp/massdataInlvlibp.lvlib</Property>
				<Property Name="Source[1].Library.allowMissingMembers" Type="Bool">true</Property>
				<Property Name="Source[1].Library.atomicCopy" Type="Bool">true</Property>
				<Property Name="Source[1].Library.LVLIBPtopLevel" Type="Bool">true</Property>
				<Property Name="Source[1].preventRename" Type="Bool">true</Property>
				<Property Name="Source[1].sourceInclusion" Type="Str">TopLevel</Property>
				<Property Name="Source[1].type" Type="Str">Library</Property>
				<Property Name="SourceCount" Type="Int">2</Property>
				<Property Name="TgtF_fileDescription" Type="Str">massdataInlvlibp.lvlibp</Property>
				<Property Name="TgtF_internalName" Type="Str">massdataInlvlibp.lvlibp</Property>
				<Property Name="TgtF_legalCopyright" Type="Str">Copyright ?2025 </Property>
				<Property Name="TgtF_productName" Type="Str">massdataInlvlibp.lvlibp</Property>
				<Property Name="TgtF_targetfileGUID" Type="Str">{F907CE31-055B-4174-9660-D228996BB2AB}</Property>
				<Property Name="TgtF_targetfileName" Type="Str">massdataInlvlibp.lvlibp</Property>
				<Property Name="TgtF_versionIndependent" Type="Bool">true</Property>
			</Item>
		</Item>
	</Item>
</Project>
